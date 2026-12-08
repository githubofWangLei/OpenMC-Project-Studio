"""Windows I/O and provenance adapters; mesh/H5M algorithms stay upstream."""
import os,tempfile,pathlib
from collections import Counter, defaultdict
from contextlib import contextmanager
from unittest.mock import patch

@contextmanager
def track_imprint_failure(core, model, owners):
    """Attach actual original-solid lineage to a rejected post-imprint tag count."""
    if not all(hasattr(core, name) for name in ('imprint_assembly', 'get_ids_from_assembly', 'check_material_tags')):
        yield
        return
    imprint = core.imprint_assembly
    check_tags = core.check_material_tags
    provenance = {}

    def observed_imprint(assembly, *args, **kwargs):
        shape, parents = imprint(assembly, *args, **kwargs)
        provenance['ids'] = core.get_ids_from_assembly(assembly)
        provenance['parents'] = parents
        return shape, parents

    def checked_tags(tags, parts):
        try:
            return check_tags(tags, parts)
        except ValueError as error:
            if (parts is model.parts and len(tags) != len(parts)
                    and 'parents' in provenance and len(tags) == len(provenance['parents'])):
                error.studio_body_issues = imprint_issues(
                    provenance['ids'], provenance['parents'].values(), model.material_tags, owners)
            raise

    with patch.object(core, 'imprint_assembly', observed_imprint), patch.object(core, 'check_material_tags', checked_tags):
        yield

def imprint_issues(original_ids, parent_groups, tokens, owners):
    if len(original_ids) != len(tokens) or len(set(original_ids)) != len(original_ids):
        return []
    by_id = dict(zip(original_ids, tokens))
    counts = Counter()
    shared = set()
    for group in parent_groups:
        parents = set(group)
        if not parents or not parents.issubset(by_id):
            return []
        counts.update(parents)
        if len(parents) > 1:
            shared.update(parents)
    details = defaultdict(list)
    for original_id, token in by_id.items():
        pieces = counts[original_id]
        if pieces != 1 or original_id in shared:
            detail = f'输入实体关联 {pieces} 个压印结果实体'
            if original_id in shared:
                detail += '，含共同来源的压印片段'
            if detail not in details[token]:
                details[token].append(detail)
    return [(owners[token][0], 'cad_to_dagmc 压印 · '+' / '.join(changes))
            for token, changes in details.items() if token in owners]

def configure(core,owners,mapping):
    if os.name=='nt':
        def get_volumes(gmsh,assembly,method='file',scale_factor=1.):
            # Upstream keeps NamedTemporaryFile open while OCC writes to it.
            # Windows denies that write. Use a closed pathname in a temp dir.
            with tempfile.TemporaryDirectory(prefix='omcps_gmsh_') as folder:
                path=pathlib.Path(folder)/'assembly.brep'
                shape=assembly.toCompound() if hasattr(assembly,'toCompound') else assembly
                shape.exportBrep(str(path))
                if not path.is_file() or not path.stat().st_size:raise ValueError('Failed to stage CAD for Gmsh')
                volumes=gmsh.model.occ.importShapes(str(path))
                gmsh.model.occ.synchronize()
            if not volumes:raise ValueError('Gmsh imported no solid volumes')
            if scale_factor!=1.:
                gmsh.model.occ.dilate(gmsh.model.getEntities(3),0.,0.,0.,scale_factor,scale_factor,scale_factor)
                gmsh.model.occ.synchronize()
            return gmsh,volumes
        core.get_volumes=get_volumes
    writer=core.vertices_to_h5m
    def capture(*args,**kwargs):
        if args:raise ValueError('Unsupported cad_to_dagmc writer signature')
        tags=kwargs['material_tags'];triangles=kwargs['triangles_by_solid_by_face']
        if len(tags)!=len(triangles):raise ValueError('Meshed volume provenance is incomplete')
        real=[]
        for token,volume in zip(tags,triangles):
            body,tag=owners[token]
            mapping.append(dict(bodyId=body['id'],sourceCellId=body['cellId'],dagmcVolumeId=int(volume),materialId=body.get('material',0),materialTag=tag))
            real.append(tag)
        kwargs['material_tags']=real
        return writer(**kwargs)
    core.vertices_to_h5m=capture
