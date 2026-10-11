#!/usr/bin/env python3
"""Generate public AOT build profile from operator-pinned provenance; default off.

No SDK dependency, private key, compilation, firmware flashing or device access.
The service still requires live platform and execution-guard readiness to enable.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile

FIELDS={'schema','provenance_sha256','compiler_patch_sha256','runtime_patch_sha256',
        'runtime_abi_revision','signing_key_id','signing_key_sha256','development'}
SAFETY=['--bounds-checks=1','--stack-bounds-checks=1','--opt-level=3','--size-level=0',
        '--disable-simd','--disable-ref-types','--enable-loop-poll']
def sha(raw):return hashlib.sha256(raw).hexdigest()
def canonical(value):return json.dumps(value,sort_keys=True,separators=(',',':')).encode('utf-8')
def unique(pairs):
    value={}
    for key,item in pairs:
        if key in value:raise ValueError('duplicate configuration field: '+key)
        value[key]=item
    return value
def hex_value(value,size):
    if not isinstance(value,str) or not re.fullmatch('[0-9a-f]{'+str(size*2)+'}',value) or not any(bytes.fromhex(value)):
        raise ValueError('invalid provenance hash or commit')
    return value
def aggregate(values):
    if not values:raise ValueError('empty patch set')
    return sha(b''.join(bytes.fromhex(hex_value(value,32)) for value in values))

def load_profile(*,enable_aot=False,source_lock=None,provenance=None,release_profile=None,
                 runtime_patches=None,target_arch=None,target_cpu=None):
    if not enable_aot:return None,[]
    if not all((source_lock,provenance,release_profile,runtime_patches,target_arch,target_cpu)):
        raise ValueError('AOT requires explicit source lock, provenance, release profile, runtime patches and target')
    for target in (target_arch,target_cpu):
        if not isinstance(target,str) or not re.fullmatch('[a-z0-9_-]{1,15}',target):raise ValueError('invalid build target')
    watched={}
    def read(path):
        path=Path(path).resolve();raw=path.read_bytes();watched[path]=sha(raw);return raw
    def document(path):
        value=json.loads(read(path).decode('utf-8'),object_pairs_hook=unique)
        if not isinstance(value,dict):raise ValueError('configuration must be an object')
        return value
    profile=document(release_profile);lock=document(source_lock);prov=document(provenance)
    if (set(profile)!=FIELDS or type(profile['schema']) is not int or profile['schema']!=1
            or type(profile['development']) is not bool or type(profile['runtime_abi_revision']) is not int
            or profile['runtime_abi_revision']!=1 or type(profile['signing_key_id']) is not int
            or not 0<=profile['signing_key_id']<=0xffffffff):raise ValueError('unsupported release profile or runtime ABI')
    for field in ('provenance_sha256','compiler_patch_sha256','runtime_patch_sha256','signing_key_sha256'):
        hex_value(profile[field],32)
    if profile['provenance_sha256']!=watched[Path(provenance).resolve()] or prov.get('schema')!=1:
        raise ValueError('untrusted compiler provenance')
    if lock.get('schema')!=1 or prov.get('source_lock_sha256')!=watched[Path(source_lock).resolve()]:
        raise ValueError('source lock differs from pinned provenance')
    if prov.get('sources')!={name:lock.get(name) for name in ('wamr','llvm')}:
        raise ValueError('compiler source commits differ from source lock')
    for name in ('wamr','llvm'):hex_value(lock[name]['commit'],20)
    options=['--target='+target_arch,'--cpu='+target_cpu,*SAFETY]
    if (target_arch,target_cpu)==('riscv32','generic-rv32'):
        options[5]='--size-level=3' # LLVM RISC-V uses the small code model.
        options += ['--target-abi=ilp32f','--cpu-features=+m,+a,+c,+f,-d']
    options_hash=sha(json.dumps(options,separators=(',',':')).encode('utf-8'))
    if (lock.get('aot_format_version')!=5 or lock.get('target_options')!=options or
            prov.get('target_options')!=options or prov.get('target_options_sha256')!=options_hash):
        raise ValueError('target or mandatory compilation options differ')
    patches=prov.get('patches')
    if not isinstance(patches,list) or not patches or not all(isinstance(p,dict) for p in patches):raise ValueError('invalid compiler patches')
    names=[p.get('name') for p in patches]
    if names!=lock.get('patches') or not all(isinstance(name,str) and name for name in names) or len(set(names))!=len(names):
        raise ValueError('compiler patch names/order mismatch')
    hashes=[]
    for item in patches:
        actual=sha(read(Path(source_lock).resolve().parent/item['name']))
        if actual!=hex_value(item.get('sha256'),32):raise ValueError('compiler patch changed')
        hashes.append(actual)
    if aggregate(hashes)!=profile['compiler_patch_sha256']:raise ValueError('compiler patch set differs')
    paths=[Path(path).resolve() for path in runtime_patches]
    if len(set(paths))!=len(paths):raise ValueError('duplicate runtime patch')
    if aggregate([sha(read(path)) for path in paths])!=profile['runtime_patch_sha256']:raise ValueError('runtime patch set differs')
    if sha(read(prov['compiler']['path']))!=hex_value(prov['compiler']['sha256'],32):raise ValueError('compiler executable changed')
    description=dict(schema=1,wamr_commit=lock['wamr']['commit'],llvm_commit=lock['llvm']['commit'],
        aot_format_version=5,target_arch=target_arch,target_cpu=target_cpu,
        compiler_patch_sha256=profile['compiler_patch_sha256'],runtime_patch_sha256=profile['runtime_patch_sha256'],
        runtime_abi_revision=1,target_options_sha256=options_hash)
    value=dict(format_version=5,target_arch=target_arch,target_cpu=target_cpu,allow_development=profile['development'],
               compat_id=sha(canonical(description)),options_sha256=options_hash,wamr_commit=lock['wamr']['commit'])
    for path,digest in watched.items():
        if sha(path.read_bytes())!=digest:raise ValueError('profile input changed during generation')
    return value,list(watched)

def header_for(value):
    header='/* Generated public TinyRT profile; activation also requires platform/guard checks. */\n#include "svc_apps_runtime_profile.h"\n'
    if value is None:return header+'static const svc_apps_runtime_profile_t tinyrt_aot_profile_candidate={0};\n'
    array=lambda name:','.join(f'0x{byte:02x}' for byte in bytes.fromhex(value[name]))
    return header+('static const svc_apps_runtime_profile_t tinyrt_aot_profile_candidate={\n'
        ' .package={.enabled=true,.allow_development='+str(value['allow_development']).lower()+
        ',.format_version=5,.target_arch="'+value['target_arch']+'",.target_cpu="'+value['target_cpu']+'",\n'
        ' .compat_id={'+array('compat_id')+'}},\n .runtime_abi_revision=1,\n'
        ' .options_sha256={'+array('options_sha256')+'},\n .wamr_commit={'+array('wamr_commit')+'}\n};\n')
def render_profile(**kwargs):return header_for(load_profile(**kwargs)[0])
def write_atomic(path,content):
    path=Path(path);path.parent.mkdir(parents=True,exist_ok=True)
    fd,temporary=tempfile.mkstemp(dir=path.parent,prefix=path.name+'.')
    try:
        with os.fdopen(fd,'w',encoding='utf-8',newline='\n') as stream:stream.write(content)
        os.replace(temporary,path)
    finally:
        if os.path.exists(temporary):os.unlink(temporary)
def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--enable-aot',action='store_true')
    for name in ('source-lock','provenance','release-profile'):parser.add_argument('--'+name,type=Path)
    parser.add_argument('--runtime-patch',type=Path,action='append')
    parser.add_argument('--target-arch');parser.add_argument('--target-cpu')
    parser.add_argument('--output',type=Path,required=True);parser.add_argument('--dependency-list',type=Path)
    args=parser.parse_args(argv)
    try:
        value,paths=load_profile(enable_aot=args.enable_aot,source_lock=args.source_lock,provenance=args.provenance,
            release_profile=args.release_profile,runtime_patches=args.runtime_patch,target_arch=args.target_arch,target_cpu=args.target_cpu)
        outputs=[args.output]+([args.dependency_list] if args.dependency_list else [])
        resolved=[p.resolve() for p in outputs]
        if len(set(resolved))!=len(resolved) or any(p in paths for p in resolved):raise ValueError('profile output cannot overwrite inputs')
        if any(any(c in str(path) for c in ('\n','\r',';')) for path in paths):raise ValueError('invalid dependency path')
        write_atomic(args.output,header_for(value))
        if args.dependency_list:write_atomic(args.dependency_list,''.join(p.as_posix()+'\n' for p in paths))
        print('TinyRT AOT profile: '+('disabled' if value is None else value['compat_id']));return 0
    except (OSError,ValueError,TypeError,KeyError) as error:parser.exit(1,'TinyRT profile failed: '+str(error)+'\n')

if __name__=='__main__':raise SystemExit(main())
