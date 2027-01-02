"""Inspect the closest independent state pair without changing pass criteria."""
import argparse
import gzip
import hashlib
import json
import struct
from pathlib import Path


def fields(path, raw=False):
    data = gzip.decompress(path.read_bytes())
    u32 = lambda pos: struct.unpack_from('<I', data, pos)[0]
    pos = 32 + 3 * u32(24) * u32(28)
    result = {}
    while pos < (u32(20) & 0x7fffffff):
        section = data[pos:pos+32].split(b'\0')[0].decode()
        end = pos + 36 + u32(pos+32)
        pos += 36
        while pos < end:
            length = data[pos]
            key = data[pos+1:pos+1+length].decode()
            pos += 1 + length
            length = u32(pos)
            pos += 4
            value = data[pos:pos+length]
            result[section+'/'+key] = (value if raw else
                                      int.from_bytes(value, 'little') if length <= 8
                                      else hashlib.sha256(value).hexdigest())
            pos += length
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('order_directory', type=Path)
    parser.add_argument('--phase', default='connection-1')
    args = parser.parse_args()
    captures = [[(p, fields(p)) for p in sorted(
        (args.order_directory/peer/'independent-captures'/args.phase).glob('*.mc'))]
        for peer in ('opengl', 'android')]
    score, i, j = min((sum(x.get(k) != y.get(k) for k in x.keys() | y.keys()), i, j)
                      for i, (_, x) in enumerate(captures[0])
                      for j, (_, y) in enumerate(captures[1]))
    a, x = captures[0][i]
    b, y = captures[1][j]
    print(json.dumps({'paths': [str(a), str(b)], 'different_fields': score,
                      'differences': {k: [x.get(k), y.get(k)] for k in sorted(x.keys() | y.keys())
                                      if x.get(k) != y.get(k)}}, indent=2))
