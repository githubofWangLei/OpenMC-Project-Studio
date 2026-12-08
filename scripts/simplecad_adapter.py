"""Use pinned igsova/SimpleCAD geometry modules without starting FreeCADGui.

The parent Qt/OCCT viewport and .omcp document stay authoritative. A worker
returns candidate BReps; the host commits only a completely valid result.
"""
def operate(request, decode, encode):
    import sys
    sys.path.insert(0, request['simplecadPath'])
    import FreeCAD as App
    import Part
    sys.path.append(str(__import__('pathlib').Path(App.getResourceDir())/'Mod'/'Part'))
    from simplecad.core import geometry as geometry
    from simplecad.modeling import forming, patterns, rotation, slicing
    V=App.Vector
    rows=request.get('bodies',[]); shapes=[decode(row['brep']) for row in rows]
    command=request['tool']; args=request.get('arguments',{}); results=[]
    def record(shape,row=None,append=False):
        geometry.validate(shape)
        item=dict(row or {},brep=encode(shape),append=append,role='solid' if shape.Solids else 'profile')
        item.pop('csg',None);item.pop('error',None);item.pop('preview',None)
        p=shape.Placement; r=p.Rotation.toMatrix()
        item['placement']={'position_mm':list(p.Base),'rotation':[r.A11,r.A12,r.A13,r.A21,r.A22,r.A23,r.A31,r.A32,r.A33]}
        results.append(item)
    if command in ('rectangle','circle','polygon'):
        origin=V(args.get('origin',[0,0,0]));plane=geometry.Plane.named(args.get('plane','XY'),origin)
        if command=='rectangle':shape=geometry.rectangle(plane,origin,origin+plane.u*args['width']+plane.v*args['height'])
        elif command=='circle':shape=geometry.circle(plane,origin,args['radius'])
        else:shape=geometry.polygon(plane,origin,origin+plane.u*args['radius'],int(args['sides']))
        record(shape,{'label':'SimpleCAD '+command,'material':0},True)
    elif command=='rotate':
        frames=rotation.frames(shapes,args.get('axis','Z'),args.get('pivot','Selection'))
        for row,shape in zip(rows,rotation.rotated(shapes,frames,args['angle'])):record(shape,row)
    elif command=='scale':
        frames=forming.scale_frames(shapes,'World',args.get('pivot','Selection'))
        for row,shape,frame in zip(rows,shapes,frames):record(forming.scaled(shape,frame,args['factors'])[0],row)
    elif command in ('grid','radial'):
        placements=patterns.grid(args['counts'],args['spacing']) if command=='grid' else patterns.radial(args['count'],args.get('axis',[0,0,1]),args.get('center',[0,0,0]),args.get('angle',360))
        for row,shape in zip(rows,shapes):
            for placement in placements:
                copy=shape.copy();copy.Placement=placement.multiply(shape.Placement);record(copy,row,True)
    elif command=='push_pull':
        if len(rows)!=1:raise ValueError('Select exactly one planar face')
        faces=rows[0].get('selectedFaces',[])
        if len(faces)!=1:raise ValueError('Use face selection mode to select one planar face')
        record(geometry.push_pull(shapes[0],shapes[0].Faces[faces[0]-1],args['distance']),rows[0])
    elif command=='extrude':
        for row,shape in zip(rows,shapes):
            if shape.Solids:raise ValueError('Extrude requires a profile; use Push/Pull for a solid face')
            record(shape.extrude(V(args['direction'])),row)
    elif command=='slice':
        plane=slicing.cut_plane(shapes,args.get('axis','Z'))
        for row,shape in zip(rows,shapes):
            pieces=slicing.split(shape,plane,args.get('offset',0))
            for index,(_,part) in enumerate(pieces):record(part,row,index>0)
    elif command=='loft':
        if len(shapes)<2:raise ValueError('Select at least two ordered profiles')
        record(forming.loft(shapes,args.get('solid',True),args.get('ruled',False)),{'label':'SimpleCAD Loft','material':0},True)
    elif command=='sweep':
        if len(shapes)!=2:raise ValueError('Select section first and path second')
        record(forming.sweep(shapes[0],shapes[1],args.get('solid',True)),{'label':'SimpleCAD Sweep','material':0},True)
    else:raise ValueError('Unsupported SimpleCAD adapter tool '+command)
    return dict(ok=True,bodies=results,engine='igsova/SimpleCAD 0.39.3',commit='dabadf33473abd40f341355cf0861082a7121ffb')
