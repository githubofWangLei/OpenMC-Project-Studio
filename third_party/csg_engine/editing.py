"""Exact CSG edits; visualization meshes are never used to write XML."""
import copy
import re
import xml.etree.ElementTree as ET
import numpy as np
from core import Geometry

def document(model):
    return ET.tostring(model.document,encoding='utf-8',xml_declaration=True)

def geometry_element(doc):
    return doc if doc.tag=='geometry' else doc.find('geometry')

def put(element,key,value):
    for child in list(element):
        if child.tag==key:element.remove(child)
    element.set(key,str(value))

def matrix(surface):
    k,c=surface.kind,surface.coeffs
    q=np.zeros((4,4),float)
    if k.endswith('torus'):raise ValueError('环面暂不支持实体变换；可编辑其原始参数')
    if k in ('x-plane','y-plane','z-plane'):
        q['xyz'.index(k[0]),3]=.5;q[3,3]=-c[0]
    elif k=='plane':q[:3,3]=np.array(c[:3])/2;q[3,3]=-c[3]
    elif k=='quadric':
        a,b,c0,d,e,f,g,h,j,k0=c
        q[:3,:3]=[[a,d/2,f/2],[d/2,b,e/2],[f/2,e/2,c0]]
        q[:3,3]=np.array([g,h,j])/2;q[3,3]=k0
    else:
        diag=np.ones(3); center=np.zeros(3)
        if k=='sphere':center=np.array(c[:3]);q[3,3]=-c[3]**2
        elif k.endswith('cylinder'):
            axis='xyz'.index(k[0]);diag[axis]=0
            center[[i for i in range(3) if i!=axis]]=c[:2];q[3,3]=-c[2]**2
        elif k.endswith('cone'):
            axis='xyz'.index(k[0]);diag[axis]=-c[3];center=np.array(c[:3])
        else:raise ValueError(f'不支持变换 {k}')
        q[:3,:3]=np.diag(diag);q[:3,3]=-diag*center
        q[3,3]+=float(np.dot(diag*center,center))
    q[3,:3]=q[:3,3]
    return q

def affine(translation,rotation,scale,pivot):
    if not np.isfinite(scale) or scale<=0:raise ValueError('缩放比例必须为正')
    a,b,c=np.radians(rotation)
    rx=np.array([[1,0,0],[0,np.cos(a),-np.sin(a)],[0,np.sin(a),np.cos(a)]])
    ry=np.array([[np.cos(b),0,np.sin(b)],[0,1,0],[-np.sin(b),0,np.cos(b)]])
    rz=np.array([[np.cos(c),-np.sin(c),0],[np.sin(c),np.cos(c),0],[0,0,1]])
    t=np.eye(4);t[:3,:3]=scale*(rz@ry@rx)
    t[:3,3]=np.array(translation)+np.array(pivot)-t[:3,:3]@pivot
    if not np.all(np.isfinite(t)):raise ValueError('变换参数必须为有限数值')
    return t

def transformed(model,ids,translation=(0,0,0),rotation=(0,0,0),scale=1,pivot=(0,0,0)):
    if not ids:raise ValueError('请先选择 cell')
    selected=[model.cells[i] for i in ids]
    if any('fill' in c for c in selected):raise ValueError('当前仅支持材料/void cell 的实体变换；fill cell 请进入其 universe 编辑')
    refs={abs(int(t)) for c in selected for t in c['_region'].tokens if re.fullmatch(r'[+-]?\d+',t)}
    if not refs:raise ValueError('无边界 cell 不能进行实体变换')
    if any(model.surfaces[i].attrs.get('boundary','transmission')=='periodic' for i in refs):
        raise ValueError('周期边界需要成对处理，暂不支持实体变换')
    inverse=np.linalg.inv(affine(translation,rotation,scale,pivot))
    doc=copy.deepcopy(model.document);root=geometry_element(doc)
    next_id=max(model.surfaces,default=0)+1;mapping={}
    for old in sorted(refs):
        s=model.surfaces[old];q=inverse.T@matrix(s)@inverse
        attrs={k:v for k,v in s.attrs.items() if k not in ('id','type','coeffs','periodic_surface_id')}
        attrs.update(id=str(next_id),type='quadric',coeffs=' '.join(format(v,'.17g') for v in
            [q[0,0],q[1,1],q[2,2],2*q[0,1],2*q[1,2],2*q[0,2],2*q[0,3],2*q[1,3],2*q[2,3],q[3,3]]))
        ET.SubElement(root,'surface',attrs);mapping[old]=next_id;next_id+=1
    for e in root.findall('cell'):
        sid=int(e.get('id',e.findtext('id')))
        if sid in ids:
            expression=model.cells[sid].get('region','')
            put(e,'region',re.sub(r'[+-]?\d+',lambda m:('-' if int(m[0])<0 else '')+str(mapping[abs(int(m[0]))]),expression))
    return Geometry.from_xml(ET.tostring(doc,encoding='utf-8'),model.path)

def update_cell(model,sid,name,material,region):
    if 'fill' in model.cells[sid]:raise ValueError('fill cell 暂不支持材料属性编辑')
    if not material.strip() or any(t!='void' and (not t.isdigit() or int(t)<=0) for t in material.split()):
        raise ValueError('材料应为正整数 ID、void 或空格分隔的材料列表')
    doc=copy.deepcopy(model.document);root=geometry_element(doc)
    for e in root.findall('cell'):
        if int(e.get('id',e.findtext('id')))==sid:
            for k,v in [('name',name),('material',material),('region',region)]:put(e,k,v)
    result=Geometry.from_xml(ET.tostring(doc,encoding='utf-8'),model.path)
    refs={abs(int(t)) for t in result.cells[sid]['_region'].tokens if re.fullmatch(r'[+-]?\d+',t)}
    if refs-result.surfaces.keys():raise ValueError('区域引用了不存在的曲面')
    return result

def boolean_cells(model,ids,operation):
    ids=sorted(set(ids))
    if len(ids)<2:raise ValueError('布尔操作至少需要选择两个 Cell')
    cells=[model.cells[i] for i in ids]
    if len({c['universe'] for c in cells})!=1 or any('fill' in c for c in cells):
        raise ValueError('布尔操作需要同一 universe 中的材料/void cell')
    if any(not c.get('region','').strip() for c in cells):raise ValueError('无边界 cell 暂不支持布尔操作')
    parts=['('+c['region']+')' for c in cells]
    if operation=='union':expression=' | '.join(parts)
    elif operation=='intersection':expression=' '.join(parts)
    elif operation=='difference':expression=parts[0]+' ~('+' | '.join(parts[1:])+')'
    else:raise ValueError('未知布尔操作')
    doc=copy.deepcopy(model.document);root=geometry_element(doc)
    for e in list(root.findall('cell')):
        sid=int(e.get('id',e.findtext('id')))
        if sid==ids[0]:put(e,'region',expression)
        elif sid in ids:root.remove(e)
    return Geometry.from_xml(ET.tostring(doc,encoding='utf-8'),model.path)
