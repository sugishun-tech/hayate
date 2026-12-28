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
_modes = ("segment","fast","exact","full","search","point","swift","refine","balanced","swift-segment","refine-segment","balanced-segment")
_fields = ("lemma","pos","reading","ctype","cform")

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
_new = _bind("new",_ptr,_ptr)
_free = _bind("free",None,_ptr)
_error = _bind("error",_str,_int)
_cost = _bind("cost",C.c_int64,_ptr)
_analyze = _bind("analyze",_int,_ptr,_str,_size,_int,C.POINTER(C.POINTER(_Token)),C.POINTER(_size))
_get = _bind("get",_int,_ptr,_u,C.POINTER(_Feature))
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

class Analyzer:
    def __init__(self, dictionary=None, *, models=None):
        self._engines = {}
        base = _root / "models" if _local.exists() else Path("/usr/share/hayate/models")
        self._models = Path(models if models is not None else os.getenv("HAYATE_MODELS",base))
        if "\x00" in str(self._models):
            raise ValueError("NUL in model path")
        self._last = None
        self._lock = RLock()
        self._m = _ptr()
        self._w = None
        path = os.fsencode(dictionary if dictionary is not None else os.getenv("HAYATE_DICT",_default))
        if b'\0' in path:
            raise ValueError("NUL in dictionary path")
        _check(_open(path,C.byref(self._m)))
        self._w = _new(self._m)
        if not self._w:
            self.close()
            raise MemoryError

    def close(self):
        with self._lock:
            for m,w in self._engines.values():
                _free(w)
                _close(m)
            self._engines.clear()
            if self._m.value:
                _free(self._w)
                _close(self._m)
                self._m = _ptr()
                self._w = None

    def __enter__(self):
        return self

    def __exit__(self,*exc):
        self.close()

    def __del__(self):
        if getattr(self,"_m",None) and globals().get("_free"):
            self.close()

    def _require_open(self):
        if not self._w:
            raise RuntimeError("analyzer is closed")

    def _engine(self,mode):
        if _modes.index(mode)<6:
            return self._m,self._w
        if mode.endswith("-segment") and mode[:-8] in self._engines:
            return self._engines[mode[:-8]]
        if mode not in self._engines:
            key = mode.split("-")[0]
            m = _ptr()
            path = os.fsencode(self._models / (key+".bin"))
            tags = None if key!=mode else os.fsencode(self._models / "tags.bin")
            _check(_open_learned(path if key=="swift" else None,
                                 path if key=="refine" else None,
                                 path if key=="balanced" else None,tags,C.byref(m)))
            w = _new(m)
            if not w:
                _close(m)
                raise MemoryError
            self._engines[mode] = m,w
        return self._engines[mode]

    def _decode(self,m,data,tokens,n,mode):
        result = []
        for i in range(n):
            t = tokens[i]
            row = {"start":t.start,"end":t.end}
            if mode not in ("point","segment","swift-segment","refine-segment","balanced-segment"):
                f = _Feature()
                _check(_get(m,t.id,C.byref(f)))
                raw = data[t.start:t.end]
                row.update(surface=raw.decode(),unknown=bool(f.unknown))
                row.update((k,getattr(f,k).decode()) for k in _fields)
                if f.unknown and mode in ("swift","refine","balanced"):
                    buf = C.create_string_buffer(len(raw)+1)
                    if not _kana(raw,len(raw),buf,len(buf)):
                        row["reading"] = buf.value.decode()
                if row["lemma"] == "*" or f.unknown:
                    row["lemma"] = row["surface"]
                if mode == "search":
                    buf = C.create_string_buffer(len(raw)+1)
                    written = _size()
                    _check(_key(raw,len(raw),buf,len(buf),C.byref(written)))
                    row["key"] = buf.raw[:written.value].decode()
            result.append(row)
        return result

    def analyze(self,text,mode="full"):
        """Return records with half-open UTF-8 byte offsets. segment/point return offsets only."""
        data = _utf8(text)
        p,n = C.POINTER(_Token)(),_size()
        with self._lock:
            self._require_open()
            m,w = self._engine(mode)
            _check(_analyze(w,data,len(data),_modes.index(mode),C.byref(p),C.byref(n)))
            self._last = w
            return self._decode(m,data,p,n.value,mode)

    @property
    def cost(self):
        """Path cost of most recent exact, segment or full analyze call."""
        with self._lock:
            self._require_open()
            return _cost(self._last or self._w)

    def wakati(self,text,mode="segment"):
        data = _utf8(text)
        if mode in ("swift","refine","balanced"):
            mode += "-segment"
        return [data[t["start"]:t["end"]].decode() for t in self.analyze(data,mode)]

    def batch(self,texts,mode="full",threads=1):
        if not isinstance(threads,int) or not 1 <= threads <= 256:
            raise ValueError("threads must be in 1..256")
        data = [_utf8(t) for t in texts]
        n = len(data)
        docs = (_Text*n)(*(_Text(d,len(d)) for d in data))
        buffers = [(_Token*len(d))() for d in data]
        out = (_Output*n)(*(_Output(b,len(b),0,0) for b in buffers))
        with self._lock:
            self._require_open()
            m,_ = self._engine(mode)
            _check(_batch(m,docs,out,n,_modes.index(mode),threads))
            results = []
            for d,r in zip(data,out):
                _check(r.status)
                results.append(self._decode(m,d,r.tokens,r.count,mode))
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
