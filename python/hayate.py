"""Hayate: offline UTF-8 tokenizer. One Analyzer serializes individual calls.
Use batch(..., threads=N) to run the native parallel implementation.
"""
import ctypes as C
import os
import re
from pathlib import Path
from threading import RLock

__all__ = ["Analyzer"]
_root = Path(__file__).resolve().parent.parent
_local = _root / "build" / "libhayate.so"
_lib = C.CDLL(os.getenv("HAYATE_LIB", str(_local) if _local.exists() else "libhayate.so"))
_default_models = _root / "models" if _local.exists() else Path("/usr/share/hayate/models")
_size, _ptr, _str, _int, _u = C.c_size_t, C.c_void_p, C.c_char_p, C.c_int, C.c_uint32
_key_changes = re.compile(r"[A-Z\u3099\u309a\uff01-\uff5e\uff61-\uff9f]").search
_fields = ("lemma", "pos", "reading", "ctype", "cform")
_cache_size = 8192  # Power of two. Only immutable model attributes are cached.
_max_input = (1 << 31) - 2


class _Token(C.Structure):
    _fields_ = [(k, _u) for k in ("start", "end", "id")]


class _Feature(C.Structure):
    _fields_ = [(k, _str) for k in _fields] + [("unknown", _int)]


class _Text(C.Structure):
    _fields_ = [("data", _str), ("size", _size)]


class _Output(C.Structure):
    _fields_ = [("tokens", C.POINTER(_Token)), ("capacity", _size),
                ("count", _size), ("status", _int)]


def _bind(name, result, *args):
    f = getattr(_lib, "hy_" + name)
    f.restype = result
    f.argtypes = args
    return f


if not hasattr(_lib, "hy_abi_version") or _bind("abi_version", C.c_uint)() != 5:
    raise ImportError("hayate requires libhayate ABI 5. Rebuild or update libhayate.so.")

_open = _bind("open_v5", _int, _str, _str, _str, C.POINTER(_ptr))
_kana = _bind("kana_reading", _int, _str, _size, _ptr, _size)
_close = _bind("close", None, _ptr)
_prefault = _bind("prefault", None, _ptr)
_new = _bind("new", _ptr, _ptr)
_free = _bind("free", None, _ptr)
_error = _bind("error", _str, _int)
_analyze = _bind("analyze_v5", _int, _ptr, _str, _size, C.POINTER(C.POINTER(_Token)), C.POINTER(_size))
_get_range = _bind("get_range", _size, _ptr, _u, C.POINTER(_Feature), _size)
_get_many = _bind("get_many", _int, _ptr, C.POINTER(_Token), _size, C.POINTER(_Feature))
_wakati = _bind("wakati_v5", _int, _ptr, _str, _size, _ptr, _size, C.POINTER(_size))
_batch = _bind("batch_v5", _int, _ptr, C.POINTER(_Text), C.POINTER(_Output), _size, C.c_uint)
_key = _bind("key_n", _int, _str, _size, _ptr, _size, C.POINTER(_size))


def _check(code):
    if code:
        error = {2: UnicodeError, 3: MemoryError, 6: OSError}.get(code, ValueError)
        raise error(_error(code).decode())


def _utf8(text):
    if isinstance(text, str):
        return text.encode()
    if isinstance(text, bytes):
        return text
    raise TypeError("expected str or UTF-8 bytes")


def _metadata(ident, f):
    return (ident, bool(f.unknown), f.lemma.decode(), f.pos.decode(),
            f.reading.decode(), f.ctype.decode(), f.cform.decode())


class Analyzer:
    """Preload one named model and an optional user_dictionary (.hyd).

    The models directory contains the default juman files and the ipadic
    and unidic subdirectories. A custom pair can still be passed via models.
    """

    def __init__(self, *, model="juman", models=None, user_dictionary=None):
        self._lock = RLock()
        if not isinstance(model, str) or model not in ("juman", "ipadic", "unidic"):
            raise ValueError("model must be juman, ipadic or unidic")
        directory = Path(models if models is not None else os.getenv("HAYATE_MODELS", _default_models))
        if model != "juman":
            directory /= model
        if "\x00" in str(directory):
            raise ValueError("NUL in model path")
        user = os.fsencode(user_dictionary) if user_dictionary is not None else None
        if user is not None and b"\0" in user:
            raise ValueError("NUL in dictionary path")

        # Serialized calls reuse the native output slots and temporary buffers.
        self._tokens = C.POINTER(_Token)()
        self._count = _size()
        self._features = (_Feature * 256)()
        self._buf = C.create_string_buffer(4096)
        self._written = _size()
        self._tokens_out = C.byref(self._tokens)
        self._count_out = C.byref(self._count)
        self._written_out = C.byref(self._written)
        self._cache = [None] * _cache_size
        self._worker = None
        self._model = _ptr()
        _check(_open(os.fsencode(directory / "refine.bin"), os.fsencode(directory / "tags.bin"),
                     user, C.byref(self._model)))
        try:
            _prefault(self._model)
            self._worker = _new(self._model)
            if not self._worker:
                raise MemoryError
            # ID 0 is reserved, then come unknown templates and frequent forms.
            first = 1
            limit = min(_cache_size, 1024)
            while first < limit:
                size = min(len(self._features), limit - first)
                n = _get_range(self._model, first, self._features, size)
                for i in range(n):
                    self._cache[first + i] = _metadata(first + i, self._features[i])
                if n < size:
                    break
                first += n
        except BaseException:
            self.close()
            raise

    def close(self):
        with self._lock:
            if self._model:
                _free(self._worker)
                _close(self._model)
                self._worker = self._model = None
                self._features = self._buf = self._cache = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def __del__(self):
        if getattr(self, "_model", None) and globals().get("_free"):
            self.close()

    def _require_open(self):
        if not self._model:
            raise RuntimeError("analyzer is closed")

    def _buffer(self, size):
        if size > len(self._buf):
            self._buf = C.create_string_buffer(max(size, 2 * len(self._buf)))
        return self._buf

    def _decode(self, data, tokens, n):
        features = self._features
        cache = self._cache
        result = []
        stop = 0
        for i in range(n):
            t = tokens[i]
            lo, hi, ident = t.start, t.end, t.id
            slot = ident & (_cache_size - 1)
            fields = cache[slot]
            if fields is None or fields[0] != ident:
                # Resolve a block on the first miss. C.byref(t) points into
                # the original contiguous token array, valid under the lock.
                if i >= stop:
                    first = i
                    stop = min(n, i + len(features))
                    _check(_get_many(self._model, C.byref(t), stop - i, features))
                fields = cache[slot] = _metadata(ident, features[i - first])
            _, unknown, lemma, pos, reading, ctype, cform = fields
            raw = data[lo:hi]
            word = raw.decode()
            key = raw
            if _key_changes(word):
                buf = self._buffer(len(raw) + 1)
                _check(_key(raw, len(raw), buf, len(buf), self._written_out))
                key = buf[:self._written.value]
            if unknown:
                buf = self._buffer(len(key) + 1)
                if not _kana(key, len(key), buf, len(buf)):
                    reading = buf.value.decode()
            result.append({"start": lo, "end": hi, "surface": word, "unknown": unknown,
                           "lemma": word if unknown or lemma == "*" else lemma,
                           "pos": pos, "reading": reading, "ctype": ctype, "cform": cform,
                           "key": word if key is raw else key.decode()})
        return result

    def analyze(self, text):
        """Return morphological records with half-open UTF-8 byte offsets."""
        data = _utf8(text)
        with self._lock:
            self._require_open()
            _check(_analyze(self._worker, data, len(data), self._tokens_out, self._count_out))
            return self._decode(data, self._tokens, self._count.value)

    def wakati(self, text):
        """Return the same surfaces without materializing morphological records."""
        data = _utf8(text)
        with self._lock:
            self._require_open()
            if len(data) > _max_input:
                _check(5)
            buf = self._buffer(2 * len(data) + 1)
            _check(_wakati(self._worker, data, len(data), buf, len(buf), self._written_out))
            # Split on ASCII space only. A token can contain NUL and Unicode whitespace.
            n = self._written.value
            return buf[:n].decode().split(" ") if n else []

    def batch(self, texts, *, threads=1):
        """Return records for each input, preserving order across native workers."""
        if not isinstance(threads, int) or not 1 <= threads <= 256:
            raise ValueError("threads must be in 1..256")
        data = [_utf8(t) for t in texts]
        if any(len(d) > _max_input for d in data):
            _check(5)
        n = len(data)
        docs = (_Text * n)(*(_Text(d, len(d)) for d in data))
        buffers = [(_Token * len(d))() for d in data]
        out = (_Output * n)(*(_Output(b, len(b), 0, 0) for b in buffers))
        with self._lock:
            self._require_open()
            _check(_batch(self._model, docs, out, n, threads))
            results = []
            for d, r in zip(data, out):
                _check(r.status)
                results.append(self._decode(d, r.tokens, r.count))
            return results

    def stream(self, chunks):
        """Iterate newline-delimited texts. Arbitrary byte splits are allowed."""
        tail = bytearray()
        for chunk in chunks:
            data = _utf8(chunk)
            i = 0
            while (end := data.find(b'\n', i)) >= 0:
                tail.extend(data[i:end])
                yield self.analyze(bytes(tail))
                tail.clear()
                i = end + 1
            tail.extend(data[i:])
        if tail:
            yield self.analyze(bytes(tail))
