"""Hayate: offline UTF-8 tokenizer. One Analyzer serializes individual calls.
Use batch(..., threads=N) to run the native parallel implementation.
"""
import ctypes as C
import os
from pathlib import Path
from threading import RLock

__all__ = ["Analyzer"]
_root = Path(__file__).resolve().parent.parent
_local = _root / "build" / "libhayate.so"
_lib = C.CDLL(os.getenv("HAYATE_LIB", str(_local) if _local.exists() else "libhayate.so"))
_default = _root / "build" / "hayate.hyd" if _local.exists() else "/usr/share/hayate/hayate.hyd"
_size, _ptr, _str, _int, _u = C.c_size_t, C.c_void_p, C.c_char_p, C.c_int, C.c_uint32
_base_modes = ("segment", "fast", "exact", "full", "search", "point")
_learned = ("swift", "refine", "balanced")  # hy_open_learned argument order
_segment = {mode: mode + "-segment" for mode in _learned}
_modes = (*_base_modes, *_learned, *_segment.values())  # hy_mode enum order
_mode_id = {mode: i for i, mode in enumerate(_modes)}
_fields = ("lemma", "pos", "reading", "ctype", "cform")
_offsets = frozenset(("segment", "point", *_segment.values()))
_cache_size = 8192  # Power of two. Only immutable model attributes are cached.


class _Token(C.Structure):
    _fields_ = [(k,_u) for k in ("start","end","id")]

class _Feature(C.Structure):
    _fields_ = [(k,_str) for k in _fields]+[("unknown",_int)]

class _Text(C.Structure):
    _fields_ = [("data",_str),("size",_size)]

class _Output(C.Structure):
    _fields_ = [("tokens",C.POINTER(_Token)),("capacity",_size),("count",_size),("status",_int)]

def _bind(name, result, *args):
    f = getattr(_lib,"hy_"+name)
    f.restype = result
    f.argtypes = args
    return f

_open = _bind("open",_int,_str,C.POINTER(_ptr))
_open_learned = _bind("open_learned",_int,_str,_str,_str,_str,C.POINTER(_ptr))
_kana = _bind("kana_reading",_int,_str,_size,_ptr,_size)
_close = _bind("close",None,_ptr)
_prefault = _bind("prefault",None,_ptr)
_new = _bind("new",_ptr,_ptr)
_free = _bind("free",None,_ptr)
_error = _bind("error",_str,_int)
_cost = _bind("cost",C.c_int64,_ptr)
_analyze = _bind("analyze",_int,_ptr,_str,_size,_int,C.POINTER(C.POINTER(_Token)),C.POINTER(_size))
_get_range = _bind("get_range",_size,_ptr,_u,C.POINTER(_Feature),_size)
_get_many = _bind("get_many",_int,_ptr,C.POINTER(_Token),_size,C.POINTER(_Feature))
_wakati = _bind("wakati",_int,_ptr,_str,_size,_int,_ptr,_size,C.POINTER(_size))
_batch = _bind("batch",_int,_ptr,C.POINTER(_Text),C.POINTER(_Output),_size,_int,_u)
_key = _bind("key_n",_int,_str,_size,_ptr,_size,C.POINTER(_size))

def _check(code):
    if code:
        error = {2:UnicodeError, 3:MemoryError, 6:OSError}.get(code,ValueError)
        raise error(_error(code).decode())

def _utf8(text):
    if isinstance(text,str):
        return text.encode()
    if isinstance(text,bytes):
        return text
    raise TypeError("expected str or UTF-8 bytes")

def _metadata(ident, f):
    return (ident, bool(f.unknown), f.lemma.decode(), f.pos.decode(),
            f.reading.decode(), f.ctype.decode(), f.cform.decode())


class Analyzer:
    """Open the dictionary and all installed learned models up front."""

    def __init__(self, dictionary=None, *, models=None):
        self._lock = RLock()
        self._owners = []
        self._engines = {}
        self._last = None
        base = _root / "models" if _local.exists() else Path("/usr/share/hayate/models")
        directory = Path(models if models is not None else os.getenv("HAYATE_MODELS", base))
        if "\x00" in str(directory):
            raise ValueError("NUL in model path")
        self._paths = {k: os.fsencode(directory / (k + ".bin")) for k in (*_learned, "tags")}
        path = os.fsencode(dictionary if dictionary is not None else os.getenv("HAYATE_DICT", _default))
        if b"\0" in path:
            raise ValueError("NUL in dictionary path")

        # All calls on this instance are serialized, so the C output slots and
        # temporary buffers belong to the instance, not to the individual call.
        self._tokens = C.POINTER(_Token)()
        self._count = _size()
        self._features = (_Feature * 256)()
        self._buf = C.create_string_buffer(4096)
        self._written = _size()
        self._tokens_out = C.byref(self._tokens)
        self._count_out = C.byref(self._count)
        self._written_out = C.byref(self._written)
        self._m = _ptr()
        _check(_open(path, C.byref(self._m)))
        try:
            engine = self._adopt(self._m)
            self._engines = dict.fromkeys(_base_modes, engine)
            keys = [k for k in _learned if os.path.isfile(self._paths[k])]
            if keys:
                self._load(keys, os.path.isfile(self._paths["tags"]))
        except BaseException:
            self.close()
            raise

    def _adopt(self, model):
        worker = None
        try:
            _prefault(model)
            worker = _new(model)
            if not worker:
                raise MemoryError
            cache = [None] * _cache_size
            # Unknown templates lead the dictionary. Learned IDs start at 1
            # and frequent forms come first. Keep space for uncommon words.
            first = 0 if model is self._m else 1
            limit = min(_cache_size, 256 if first == 0 else 1024)
            while first < limit:
                size = min(len(self._features), limit - first)
                n = _get_range(model, first, self._features, size)
                for i in range(n):
                    cache[first + i] = _metadata(first + i, self._features[i])
                if n < size:
                    break
                first += n
            engine = model, worker, cache
            self._owners.append(engine)
            return engine
        except BaseException:
            _free(worker)
            _close(model)
            raise

    def _load(self, keys, with_tags):
        model = _ptr()
        paths = [self._paths[k] if k in keys else None for k in _learned]
        tags = self._paths["tags"] if with_tags else None
        _check(_open_learned(*paths, tags, C.byref(model)))
        engine = self._adopt(model)
        for k in keys:
            self._engines[_segment[k]] = engine
            if with_tags:
                self._engines[k] = engine

    def close(self):
        with self._lock:
            self._engines.clear()
            while self._owners:
                model, worker, _ = self._owners.pop()
                _free(worker)
                _close(model)
            self._last = self._m = None
            self._features = self._buf = None

    def __enter__(self):
        return self

    def __exit__(self,*exc):
        self.close()

    def __del__(self):
        if getattr(self, "_owners", None) and globals().get("_free"):
            self.close()

    def _require_open(self):
        if not self._owners:
            raise RuntimeError("analyzer is closed")

    def _engine(self, mode):
        self._require_open()
        if mode not in self._engines:
            if mode not in _mode_id:
                raise ValueError(f"unknown mode: {mode!r}")
            # Partial installations may acquire a missing file after opening.
            # A complete installation never enters this branch.
            self._load((mode.partition("-")[0],), mode in _learned)
        return self._engines[mode]

    def _buffer(self, size):
        if size > len(self._buf):
            self._buf = C.create_string_buffer(max(size, 2 * len(self._buf)))
        return self._buf

    def _decode(self, engine, data, tokens, n, mode):
        if mode in _offsets:
            result = []
            for i in range(n):
                t = tokens[i]
                result.append({"start": t.start, "end": t.end})
            return result
        model, _, cache = engine
        features = self._features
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
                    _check(_get_many(model, C.byref(t), stop - i, features))
                fields = cache[slot] = _metadata(ident, features[i - first])
            _, unknown, lemma, pos, reading, ctype, cform = fields
            raw = data[lo:hi]
            word = raw.decode()
            if unknown and mode in _learned:
                buf = self._buffer(len(raw) + 1)
                if not _kana(raw, len(raw), buf, len(buf)):
                    reading = buf.value.decode()
            row = {"start": lo, "end": hi, "surface": word, "unknown": unknown,
                   "lemma": word if unknown or lemma == "*" else lemma,
                   "pos": pos, "reading": reading, "ctype": ctype, "cform": cform}
            if mode == "search":
                buf = self._buffer(len(raw) + 1)
                _check(_key(raw, len(raw), buf, len(buf), self._written_out))
                row["key"] = buf[:self._written.value].decode()
            result.append(row)
        return result

    def analyze(self, text, mode="full"):
        """Return records with half-open UTF-8 byte offsets. segment/point return offsets only."""
        data = _utf8(text)
        with self._lock:
            engine = self._engine(mode)
            worker = engine[1]
            _check(_analyze(worker, data, len(data), _mode_id[mode],
                            self._tokens_out, self._count_out))
            self._last = worker
            return self._decode(engine, data, self._tokens, self._count.value, mode)

    @property
    def cost(self):
        """Path cost of most recent exact, segment or full analyze call."""
        with self._lock:
            self._require_open()
            return _cost(self._last) if self._last else 0

    def wakati(self, text, mode="segment"):
        """Return surfaces directly, without materializing Python token records."""
        data = _utf8(text)
        mode = _segment.get(mode, mode)
        with self._lock:
            _, worker, _ = self._engine(mode)
            if len(data) > (1 << 31) - 2:  # HY_MAX_INPUT: reject before reserving output.
                _check(5)
            buf = self._buffer(2 * len(data) + 1)
            _check(_wakati(worker, data, len(data), _mode_id[mode], buf, len(buf),
                           self._written_out))
            self._last = worker
            # Only ASCII space is a separator. Tokens may contain NUL or
            # Unicode whitespace that the native engine keeps as text.
            n = self._written.value
            return buf[:n].decode().split(" ") if n else []

    def batch(self,texts,mode="full",threads=1):
        if not isinstance(threads,int) or not 1 <= threads <= 256:
            raise ValueError("threads must be in 1..256")
        data = [_utf8(t) for t in texts]
        n = len(data)
        docs = (_Text*n)(*(_Text(d,len(d)) for d in data))
        buffers = [(_Token*len(d))() for d in data]
        out = (_Output*n)(*(_Output(b,len(b),0,0) for b in buffers))
        with self._lock:
            engine = self._engine(mode)
            _check(_batch(engine[0],docs,out,n,_mode_id[mode],threads))
            results = []
            for d,r in zip(data,out):
                _check(r.status)
                results.append(self._decode(engine,d,r.tokens,r.count,mode))
            return results

    def stream(self,chunks,mode="full"):
        """Iterate newline-delimited texts. Arbitrary byte splits are allowed."""
        tail = bytearray()
        for chunk in chunks:
            data = _utf8(chunk)
            i = 0
            while (end := data.find(b'\n',i)) >= 0:
                tail.extend(data[i:end])
                yield self.analyze(bytes(tail),mode)
                tail.clear()
                i = end+1
            tail.extend(data[i:])
        if tail:
            yield self.analyze(bytes(tail),mode)
