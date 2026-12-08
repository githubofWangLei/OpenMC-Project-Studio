"""Standalone OpenMC CSG reader. No OpenMC runtime or nuclear data required."""
from dataclasses import dataclass
from pathlib import Path
import re
import xml.etree.ElementTree as ET
import numpy as np

COUNTS = {'x-plane':1,'y-plane':1,'z-plane':1,'plane':4,
          'x-cylinder':3,'y-cylinder':3,'z-cylinder':3,'sphere':4,
          'x-cone':4,'y-cone':4,'z-cone':4,'quadric':10,
          'x-torus':6,'y-torus':6,'z-torus':6}

def field(e, key, default=''):
    return e.get(key, e.findtext(key, default=default)).strip()

class Region:
    def __init__(self, expression):
        self.expression = expression
        self.tokens = re.findall(r'[+-]?\d+|[()|~]', expression)
        if re.sub(r'\s+', '', expression) != ''.join(self.tokens):
            raise ValueError('区域表达式包含非法字符')
        self.i = 0
        self.tree = self.union() if self.tokens else ('all',)
        if self.i != len(self.tokens):
            raise ValueError('区域表达式存在多余符号')

    def peek(self):
        return self.tokens[self.i] if self.i < len(self.tokens) else None

    def union(self):
        nodes = [self.intersection()]
        while self.peek() == '|':
            self.i += 1
            nodes.append(self.intersection())
        return self.balanced('or',nodes)

    def intersection(self):
        nodes = [self.atom()]
        while self.peek() is not None and self.peek() not in (')','|'):
            nodes.append(self.atom())
        return self.balanced('and',nodes)

    @staticmethod
    def balanced(op,nodes):
        while len(nodes)>1:
            nodes=[(op,nodes[i],nodes[i+1]) if i+1<len(nodes) else nodes[i] for i in range(0,len(nodes),2)]
        return nodes[0]

    def atom(self):
        token = self.peek()
        self.i += 1
        if token == '~':
            return ('not', self.atom())
        if token == '(':
            node = self.union()
            if self.peek() != ')':
                raise ValueError('区域表达式缺少右括号')
            self.i += 1
            return node
        if token is None or token in (')','|'):
            raise ValueError('区域表达式缺少操作数')
        value = int(token)
        if value == 0:
            raise ValueError('曲面 ID 不能为 0')
        return ('half', value)

    def evaluate(self, values, shape):
        def walk(n):
            if n[0] == 'all': return np.ones(shape, bool)
            if n[0] == 'half':
                v = values[abs(n[1])]
                return v >= 0 if n[1] > 0 else v < 0
            if n[0] == 'not': return ~walk(n[1])
            a,b = walk(n[1]),walk(n[2])
            return a & b if n[0] == 'and' else a | b
        return walk(self.tree)

    def signed(self,values,shape):
        """Continuous CSG field, negative inside; used only for preview meshing."""
        def walk(n):
            if n[0]=='all':return np.full(shape,-1.)
            if n[0]=='half':return values[abs(n[1])] * (-1 if n[1]>0 else 1)
            if n[0]=='not':return -walk(n[1])
            a,b=walk(n[1]),walk(n[2])
            return np.maximum(a,b) if n[0]=='and' else np.minimum(a,b)
        return walk(self.tree)

@dataclass
class Surface:
    id: int
    kind: str
    coeffs: list
    attrs: dict

    def evaluate(self, x,y,z):
        c,k = self.coeffs,self.kind
        if k in ('x-plane','y-plane','z-plane'):
            return {'x-plane':x,'y-plane':y,'z-plane':z}[k]-c[0]
        if k == 'plane': return c[0]*x+c[1]*y+c[2]*z-c[3]
        if k == 'sphere': return (x-c[0])**2+(y-c[1])**2+(z-c[2])**2-c[3]**2
        if k.endswith('cylinder'):
            a,b = {'x':(y,z),'y':(x,z),'z':(x,y)}[k[0]]
            return (a-c[0])**2+(b-c[1])**2-c[2]**2
        if k.endswith('cone'):
            d=[x-c[0],y-c[1],z-c[2]]
            axis='xyz'.index(k[0])
            return sum(d[i]**2 for i in range(3) if i != axis)-c[3]*d[axis]**2
        if k == 'quadric':
            a,b,c0,d,e,f,g,h,j,k0=c
            return a*x*x+b*y*y+c0*z*z+d*x*y+e*y*z+f*x*z+g*x+h*y+j*z+k0
        if k.endswith('torus'):
            d=[x-c[0],y-c[1],z-c[2]]
            axis='xyz'.index(k[0])
            radial=np.sqrt(sum(d[i]**2 for i in range(3) if i != axis))
            return d[axis]**2/c[4]**2+(radial-c[3])**2/c[5]**2-1
        raise ValueError(f'暂不支持曲面类型 {k}')

class Geometry:
    @classmethod
    def read(cls, path,progress=None):
        if Path(path).suffix.lower()=='.h5m':
            from dagmc_reader import read_h5m
            return read_h5m(path,progress=progress)
        raw=Path(path).read_bytes()
        if b'<!DOCTYPE' not in raw.upper() and b'<!ENTITY' not in raw.upper():
            xml=ET.fromstring(raw);root=xml.find('geometry') if xml.tag=='model' else xml
            if root is not None and root.find('dagmc_universe') is not None:
                if len(root)!=1:raise ValueError('当前支持直接打开 .h5m 或仅含一个 dagmc_universe 的 XML；混合 CSG/DAGMC 裁剪与重复填充尚不支持')
                from dagmc_reader import read_h5m
                dag=root.find('dagmc_universe');filename=field(dag,'filename')
                if not filename:raise ValueError('dagmc_universe 缺少 filename')
                if len(dag):raise ValueError('此 DAGMC XML 含覆盖设置，请直接打开 H5M 查看原始材料；尚不应用 XML 材料覆盖')
                obj=read_h5m(Path(path).resolve().parent/filename,progress,int(field(dag,'id','0')),float(field(dag,'length_multiplier','1')))
                obj.issues.append('体编号采用 H5M GLOBAL_ID；不模拟 OpenMC 运行时 auto_geom_ids 编号重排。')
                return obj
        obj=cls.from_xml(raw,str(Path(path).resolve()))
        material_path=Path(path).parent/'materials.xml'
        if material_path.exists():
            try:obj.load_materials(material_path)
            except (ValueError,ET.ParseError,OSError) as exc:obj.issues.append(f'材料文件读取失败：{exc}')
        return obj

    def load_materials(self,path):
        raw=Path(path).read_bytes()
        if b'<!DOCTYPE' in raw.upper() or b'<!ENTITY' in raw.upper():raise ValueError('材料 XML 不接受 DTD/实体')
        self.materials={e.get('id'):dict(e.attrib) for e in ET.fromstring(raw).findall('material')}
        self.material_path=str(path)

    @classmethod
    def from_xml(cls, raw, path='未保存.xml'):
        obj=cls()
        obj.path=path
        obj.materials={};obj.material_path=None
        if b'<!DOCTYPE' in raw.upper() or b'<!ENTITY' in raw.upper():
            raise ValueError('不接受带有 DTD 或实体声明的 XML')
        root=ET.fromstring(raw)
        obj.document=root
        if root.tag == 'model': root=root.find('geometry')
        if root is None or root.tag != 'geometry':
            raise ValueError('需要 geometry.xml，或包含 geometry 的 model.xml')
        obj.surfaces={}; obj.cells={}; obj.lattices={}; obj.issues=[]
        obj.raw=ET.tostring(root, encoding='unicode')
        for e in root:
            if e.tag not in ('surface','cell','lattice','hex_lattice','dagmc_universe'):
                obj.issues.append(f'未识别元素：{e.tag}')
                continue
            attrs=dict(e.attrib)
            for child in e:
                attrs[child.tag]=' '.join(child.itertext()).strip()
            sid=int(field(e,'id'))
            if sid < 0: raise ValueError('ID 不能为负数')
            target=obj.surfaces if e.tag=='surface' else obj.cells if e.tag=='cell' else obj.lattices
            if sid in target: raise ValueError(f'{e.tag} 重复 ID：{sid}')
            if e.tag == 'surface':
                kind=field(e,'type'); coeffs=list(map(float,field(e,'coeffs').split()))
                if kind not in COUNTS: raise ValueError(f'未知曲面类型：{kind}')
                if len(coeffs)!=COUNTS[kind] or not np.all(np.isfinite(coeffs)):
                    raise ValueError(f'曲面 {sid} 系数数量或数值错误')
                if kind.endswith('torus') and min(coeffs[3:])<=0:
                    raise ValueError(f'曲面 {sid} 环面半径必须为正')
                target[sid]=Surface(sid,kind,coeffs,attrs)
            else:
                attrs['id']=str(sid)
                if e.tag=='cell':
                    attrs.setdefault('universe','0')
                    attrs['_region']=Region(attrs.get('region',''))
                    if 'fill' in attrs and 'material' in attrs:
                        obj.issues.append(f'Cell {sid} 同时设置 fill 与 material')
                target[sid]=attrs
        universes={int(c['universe']) for c in obj.cells.values()}
        filled={int(c['fill']) for c in obj.cells.values() if 'fill' in c}
        # Lattice universes are also referenced, so they cannot be root universes.
        for lattice in obj.lattices.values():
            filled.update(map(int,re.findall(r'\d+',lattice.get('universes',''))))
            if 'outer' in lattice: filled.add(int(lattice['outer']))
        obj.roots=sorted(universes-filled)
        for sid,c in obj.cells.items():
            refs={abs(int(t)) for t in c['_region'].tokens if re.fullmatch(r'[+-]?\d+',t)}
            missing=refs-obj.surfaces.keys()
            if missing: obj.issues.append(f'Cell {sid} 引用不存在的曲面：{sorted(missing)}')
            if 'fill' in c and int(c['fill']) not in universes | obj.lattices.keys():
                obj.issues.append(f'Cell {sid} 引用不存在的 fill：{c["fill"]}')
        if len(obj.roots)!=1: obj.issues.append(f'根 universe 不唯一：{obj.roots}，请手动选择截面层级')
        if obj.lattices: obj.issues.append('晶格/DAGMC 已读取元数据；首版截面不展开这些填充')
        if any('fill' in c for c in obj.cells.values()):
            obj.issues.append('包含嵌套 universe；三维完整模式递归展开并裁剪父 cell，二维截面仍显示当前层级')
        return obj

    def slice(self, universe, plane, position, center, width, resolution):
        axis=np.linspace(-width/2,width/2,resolution,endpoint=False)+width/(2*resolution)
        u,v=np.meshgrid(axis+center[0],axis[::-1]+center[1])
        w=np.full_like(u,position)
        x,y,z={'XY':(u,v,w),'XZ':(u,w,v),'YZ':(w,u,v)}[plane]
        selected=[c for c in self.cells.values() if int(c['universe'])==universe]
        refs={abs(int(t)) for c in selected for t in c['_region'].tokens if re.fullmatch(r'[+-]?\d+',t)}
        values={s:self.surfaces[s].evaluate(x,y,z) for s in refs}
        labels=np.zeros(u.shape,np.int32); hits=np.zeros(u.shape,np.int32)
        ids=[]
        for index,c in enumerate(selected,1):
            mask=c['_region'].evaluate(values,u.shape)
            labels[mask]=index; hits[mask]+=1; ids.append(int(c['id']))
        return labels,hits,ids

    def report(self):
        return dict(file=self.path,surfaces={k:v.attrs for k,v in self.surfaces.items()},
                    cells={k:{a:b for a,b in v.items() if not a.startswith('_')} for k,v in self.cells.items()},
                    lattices=self.lattices,root_universes=self.roots,issues=self.issues,materials=self.materials,material_path=self.material_path)
