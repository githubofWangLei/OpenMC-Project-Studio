"""Bounded, read-only inspection of OpenMC HDF5 and text output."""
import itertools
import math
from pathlib import Path

PAGE = 128


def printable(value):
    if isinstance(value, bytes):
        return value.decode('utf-8','replace')[:4096]
    if getattr(value, 'dtype', None) is not None and value.dtype.names:
        return {k: printable(value[k]) for k in value.dtype.names}
    if hasattr(value, 'shape') and value.shape:
        return [printable(v) for v in value.flat[:32]]
    if hasattr(value, 'item'):
        return printable(value.item())
    if isinstance(value, (int, bool, str)):
        return value
    if isinstance(value, float) and math.isfinite(value):
        return value
    return str(value)[:4096]


class RawOutput:
    def __init__(self, filename):
        self.path = Path(filename)
        self.h5 = None
        self.filetype = 'text'
        if self.path.suffix.lower() in ('.h5','.hdf5'):
            import h5py
            self.h5 = h5py.File(self.path,'r')
            self.filetype = printable(self.h5.attrs.get('filetype','HDF5'))

    def page(self, request):
        offset = max(0,int(request.get('offset',0)))
        if self.h5 is None:
            # Byte pages also work for very long tally lines and incomplete final lines.
            size = self.path.stat().st_size
            block = 32768
            offset = min(offset,max(0,(size-1)//block*block))
            with self.path.open('rb') as stream:
                stream.seek(offset)
                raw = stream.read(block)
                # Assign a UTF-8 character spanning two pages to the first page.
                start = 0
                while start < len(raw) and raw[start] & 0xc0 == 0x80:
                    start += 1
                tail = bytearray()
                for b in stream.read(3):
                    if b & 0xc0 != 0x80:
                        break
                    tail.append(b)
            return dict(path='/',type='text',offset=offset,total=size,step=block,
                        text=(raw[start:]+tail).decode('utf-8-sig','replace'))
        import h5py
        import numpy as np
        path=request.get('path','/')
        node=self.h5[path]
        attributes={}
        for key in itertools.islice(node.attrs,128):
            attr=node.attrs.get_id(key)
            if attr.get_storage_size() <= 65536:
                attributes[key]=printable(node.attrs[key])
            else:
                attributes[key]=f'{attr.shape} · {attr.dtype}'
        info=dict(path=path,filetype=self.filetype,attrs=attributes,step=PAGE)
        if isinstance(node,h5py.Group):
            total=len(node)
            offset=min(offset,max(0,(total-1)//PAGE*PAGE))
            children=[]
            for name in itertools.islice(node,offset,offset+PAGE):
                link=node.get(name,getlink=True)
                if not isinstance(link,h5py.HardLink):
                    children.append(dict(name=name,type='link'))
                    continue
                obj=node[name]
                children.append(dict(name=name,type='group' if isinstance(obj,h5py.Group) else 'dataset'))
            return dict(info,type='group',children=children,total=total,offset=offset)
        total=int(node.size or 0)
        offset=min(offset,max(0,(total-1)//PAGE*PAGE))
        values=[]
        for index in range(offset,min(total,offset+PAGE)):
            coords=tuple(int(v) for v in np.unravel_index(index,node.shape)) if node.shape else ()
            values.append(dict(index=list(coords),value=printable(node[coords])))
        return dict(info,type='dataset',shape=node.shape,dtype=str(node.dtype),total=total,
                    offset=offset,values=values)

    def close(self):
        if self.h5 is not None:
            self.h5.close()

