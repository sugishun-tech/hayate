#!/usr/bin/env python3
"""Check malformed model rejection, API bounds, short buffers and kana."""
import ctypes as C
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
sys.dont_write_bytecode=True
from evaluate import Token, Feature

def check(path):
    with tempfile.TemporaryDirectory() as tmp:
        so=Path(tmp)/'lib.so'
        subprocess.run(['cc','-std=c17','-pedantic','-Wall','-Wextra','-O2','-shared','-fPIC',
                        '-Iinclude','tags/tags.c','-o',so],check=True)
        lib=C.CDLL(str(so))
        lib.ht_load.argtypes=[C.c_char_p]
        lib.ht_load.restype=C.c_void_p
        lib.ht_destroy.argtypes=[C.c_void_p]
        lib.ht_destroy.restype=None
        lib.ht_tag.argtypes=[C.c_void_p,C.c_char_p,C.POINTER(Token),C.c_size_t]
        lib.ht_get.argtypes=[C.c_void_p,C.c_uint32,C.POINTER(Feature)]
        lib.ht_reading.argtypes=[C.c_char_p,C.c_size_t,C.c_char_p,C.c_size_t]
        lib.ht_destroy(None)
        assert not lib.ht_load(None)
        m=lib.ht_load(os.fsencode(path))
        assert m
        assert not lib.ht_tag(m,None,None,0)
        assert lib.ht_tag(m,None,None,1)
        assert lib.ht_get(m,0,C.byref(Feature()))
        assert lib.ht_get(m,0xffffffff,C.byref(Feature()))
        bad=(Token*2)(Token(0,2,0),Token(1,2,0))
        assert lib.ht_tag(m,b'12',bad,2)
        raw=(C.c_char*6)(*b'X\0Y888')
        words=(Token*2)(Token(0,3,0),Token(3,6,0))
        assert not lib.ht_tag(m,C.cast(raw,C.c_char_p),words,2)
        assert words[0].id==1 and words[1].id>2
        lib.ht_destroy(m)
        text='ヴァイオリンーとピアノ'.encode()
        buf=C.create_string_buffer(len(text)+1)
        assert lib.ht_reading(text,len(text),buf,len(text))
        assert not lib.ht_reading(text,len(text),buf,len(buf))
        assert buf.value.decode()=='ゔぁいおりんーとぴあの'
        for bad in [b'',b'123',b'\xe3\x00\x81',b'\xe3\x81', '漢'.encode()]:
            assert lib.ht_reading(bad,len(bad),buf,len(buf))

        # Mutate a private copy. Never truncate or patch a mapped model.
        damaged=Path(tmp)/'corrupt.ht'
        shutil.copyfile(path,damaged)
        with damaged.open('r+b',buffering=0) as f:
            _,records,groups,nodes,hot,cold,pool,base,first=struct.unpack('<8s8I',f.read(40))
            slot=40+65536*4
            entry=slot+8*(hot+cold)
            group=entry+20*records
            tree=group+32*groups
            line=tree+16*nodes
            def reject(offset,word):
                f.seek(offset)
                old=f.read(4)
                f.seek(offset)
                f.write(struct.pack('<I',word))
                assert not lib.ht_load(bytes(damaged)),offset
                f.seek(offset)
                f.write(old)
            for off,v in [(0,0),(8,0xffffffff),(20,3),(40,base),(slot+4,base),
                          (entry,0x80000000),(entry+4,groups),(entry+8,pool),
                          (group,pool),(line+4,0xffffffff)]:
                reject(off,v)
            if nodes>1:
                reject(tree+16,12)
                reject(tree+24,0x80000001) # self-reference
            f.truncate(39)
            assert not lib.ht_load(bytes(damaged))
    print('tag API and model validation passed')

if __name__=='__main__':
    check(Path(sys.argv[1]))
