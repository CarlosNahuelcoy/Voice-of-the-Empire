"""Reads Paradox binary meshes (.mesh, "@@b@") into a tree of objects with properties."""
import struct

class Node:
    def __init__(self, name, depth):
        self.name, self.depth, self.props, self.children = name, depth, {}, []
    def find(self, name):
        for c in self.children:
            if c.name == name: return c
        return None
    def walk(self):
        yield self
        for c in self.children: yield from c.walk()

def load(path):
    d = open(path, 'rb').read()
    if d[:4] != b'@@b@': raise ValueError('not a binary pdx mesh')
    i = 4
    root = Node('root', 0); stack = [root]
    while i < len(d):
        c = d[i:i+1]
        if c == b'!':
            n = d[i+1]; name = d[i+2:i+2+n].decode('latin1'); i += 2 + n
            t = d[i:i+1]; cnt = struct.unpack_from('<I', d, i+1)[0]; i += 5
            if t == b'i': val = list(struct.unpack_from('<%di' % cnt, d, i)); i += 4*cnt
            elif t == b'f': val = list(struct.unpack_from('<%df' % cnt, d, i)); i += 4*cnt
            elif t == b's':
                val = []
                for _ in range(cnt):
                    ln = struct.unpack_from('<I', d, i)[0]; i += 4
                    val.append(d[i:i+ln].rstrip(b'\0').decode('latin1')); i += ln
            else: raise ValueError('type %r at %d' % (t, i))
            stack[-1].props[name] = val
        elif c == b'[':
            depth = 0
            while d[i:i+1] == b'[': depth += 1; i += 1
            e = d.index(b'\0', i); name = d[i:e].decode('latin1'); i = e + 1
            while stack[-1].depth >= depth: stack.pop()
            node = Node(name, depth); stack[-1].children.append(node); stack.append(node)
        else:
            raise ValueError('byte %r at %d' % (c, i))
    return root

if __name__ == '__main__':
    import sys
    r = load(sys.argv[1])
    for n in r.walk():
        print('  ' * n.depth + n.name, {k: (v if len(v) < 6 else '%d items' % len(v)) for k, v in n.props.items()})
