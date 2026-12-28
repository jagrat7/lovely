"""From the repository root. Make a loose, 4x4 tiled scene with LZ4-wrapped PNG mips."""
import ctypes as c
import json
import shutil
import struct
import zlib
from pathlib import Path

lz4 = c.CDLL('liblz4.so.1')
out = Path('build/freeze/big')
shutil.copytree('test/engine/scenes/layers', out, dirs_exist_ok=True)
scene = json.loads((out / 'scene.json').read_text())
base = scene['objects'][0]
scene['objects'] = []
(out / 'shaders/checker.frag').write_text('''varying vec2 v_TexCoord;
uniform sampler2D g_Texture0;
void main() { gl_FragColor = texSample2D(g_Texture0, v_TexCoord); }
''')

def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))

def ints(*args):
    return struct.pack('<' + 'I'*len(args), *args)

n = 2048
for i in range(16):
    name = f'bench{i}'
    scene['objects'].append(dict(base, id=i+1, name=name, image=f'models/{name}.json',
        size='80 45', origin=f'{40+80*(i%4)} {22.5+45*(i//4)} 0'))
    (out / f'models/{name}.json').write_text(json.dumps({'material': f'materials/{name}.json'}))
    material = json.loads((out / 'materials/checker.json').read_text())
    material['passes'][0]['textures'] = [name]
    (out / f'materials/{name}.json').write_text(json.dumps(material))
    row = b''.join(bytes((x, i*15, 255-x, 255)) for x in range(256))*8
    raw = b''.join(b'\0'+row[y%256*4:]+row[:y%256*4] for y in range(n))
    png = b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',n,n,8,6,0,0,0))
    png += chunk(b'IDAT',zlib.compress(raw,1))+chunk(b'IEND',b'')
    buf = c.create_string_buffer(lz4.LZ4_compressBound(len(png)))
    size = lz4.LZ4_compress_default(png,buf,len(png),len(buf))
    assert size
    data = b'TEXV0005\0TEXI0001\0'+ints(0,2,n,n,n,n,0)+b'TEXB0003\0'
    (out / f'materials/{name}.tex').write_bytes(data+ints(1,13,1,n,n,1,len(png),size)+buf.raw[:size])
(out / 'scene.json').write_text(json.dumps(scene))
