#!/usr/bin/env python3
"""Generate the public AOT build profile from the SDK toolchain pin; default off.

The pin is checked against the core's real source lock and WAMR patches, so a
patch change cannot leave firmware claiming the SDK compiler's compat_id.
No compilation, firmware flashing or device access. The service still requires
live platform and execution-guard readiness to enable.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile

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
        raise ValueError('invalid pin hash or commit')
    return value
def aggregate(values):
    if not values:raise ValueError('empty patch set')
    return sha(b''.join(bytes.fromhex(hex_value(value,32)) for value in values))

def load_profile(*,enable_aot=False,pin=None,source_lock=None,runtime_patches=None,target_arch=None,target_cpu=None):
    if not enable_aot:return None,[]
    if not all((pin,source_lock,runtime_patches,target_arch,target_cpu)):
        raise ValueError('AOT requires explicit SDK pin, source lock, runtime patches and target')
    for target in (target_arch,target_cpu):
        if not isinstance(target,str) or not re.fullmatch('[a-z0-9_-]{1,15}',target):raise ValueError('invalid build target')
    watched={}
    def read(path):
        path=Path(path).resolve();raw=path.read_bytes();watched[path]=sha(raw);return raw
    def document(path):
        value=json.loads(read(path).decode('utf-8'),object_pairs_hook=unique)
        if not isinstance(value,dict):raise ValueError('configuration must be an object')
        return value
    profile=document(pin);lock=document(source_lock)
    if (type(profile.get('schema')) is not int or profile['schema']!=1 or profile.get('aot_format')!=5
            or profile.get('runtime_abi_revision')!=1):raise ValueError('unsupported SDK pin or runtime ABI')
    if lock.get('schema')!=1 or lock.get('aot_format_version')!=5:raise ValueError('unsupported source lock')
    # 锁文件是文本：按 LF 换行计算摘要，Windows 下 CRLF 签出也得到相同结果。
    lock_lf=Path(source_lock).resolve().read_bytes().replace(b'\r\n',b'\n')
    if hex_value(profile.get('source_lock_sha256'),32)!=sha(lock_lf):
        raise ValueError('source lock differs from SDK pin')
    for name in ('wamr','llvm'):
        if hex_value(lock[name]['commit'],20)!=profile.get(name+'_commit'):raise ValueError('source commits differ from SDK pin')
    options=['--target='+target_arch,'--cpu='+target_cpu,*SAFETY]
    if (target_arch,target_cpu)==('riscv32','generic-rv32'):
        options[5]='--size-level=3' # LLVM RISC-V uses the small code model.
        options += ['--target-abi=ilp32f','--cpu-features=+m,+a,+c,+f,-d']
    options_hash=sha(json.dumps(options,separators=(',',':')).encode('utf-8'))
    if lock.get('target_options')!=options or profile.get('options')!=options or profile.get('options_sha256')!=options_hash:
        raise ValueError('target or mandatory compilation options differ')
    names=lock.get('patches')
    if not isinstance(names,list) or not names or not all(isinstance(name,str) and name for name in names) or len(set(names))!=len(names):
        raise ValueError('invalid compiler patches')
    if aggregate([sha(read(Path(source_lock).resolve().parent/name)) for name in names])!=hex_value(profile.get('compiler_patch_sha256'),32):
        raise ValueError('compiler patch set differs from SDK pin')
    paths=[Path(path).resolve() for path in runtime_patches]
    if len(set(paths))!=len(paths):raise ValueError('duplicate runtime patch')
    if aggregate([sha(read(path)) for path in paths])!=hex_value(profile.get('runtime_patch_sha256'),32):
        raise ValueError('runtime patch set differs from SDK pin')
    description=dict(schema=1,wamr_commit=lock['wamr']['commit'],llvm_commit=lock['llvm']['commit'],
        aot_format_version=5,target_arch=target_arch,target_cpu=target_cpu,
        compiler_patch_sha256=profile['compiler_patch_sha256'],runtime_patch_sha256=profile['runtime_patch_sha256'],
        runtime_abi_revision=1,target_options_sha256=options_hash)
    compat=sha(canonical(description))
    if compat!=profile.get('compat_id'):raise ValueError('compat_id differs from SDK pin')
    value=dict(format_version=5,target_arch=target_arch,target_cpu=target_cpu,
               compat_id=compat,options_sha256=options_hash,wamr_commit=lock['wamr']['commit'])
    for path,digest in watched.items():
        if sha(path.read_bytes())!=digest:raise ValueError('profile input changed during generation')
    return value,list(watched)

def header_for(value):
    header='/* Generated public TinyRT profile; activation also requires platform/guard checks. */\n#include "svc_apps_runtime_profile.h"\n'
    if value is None:return header+'static const svc_apps_runtime_profile_t tinyrt_aot_profile_candidate={0};\n'
    array=lambda name:','.join(f'0x{byte:02x}' for byte in bytes.fromhex(value[name]))
    return header+('static const svc_apps_runtime_profile_t tinyrt_aot_profile_candidate={\n'
        ' .package={.enabled=true'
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
    for name in ('pin','source-lock'):parser.add_argument('--'+name,type=Path)
    parser.add_argument('--runtime-patch',type=Path,action='append')
    parser.add_argument('--target-arch');parser.add_argument('--target-cpu')
    parser.add_argument('--output',type=Path,required=True);parser.add_argument('--dependency-list',type=Path)
    args=parser.parse_args(argv)
    try:
        value,paths=load_profile(enable_aot=args.enable_aot,pin=args.pin,source_lock=args.source_lock,
            runtime_patches=args.runtime_patch,target_arch=args.target_arch,target_cpu=args.target_cpu)
        outputs=[args.output]+([args.dependency_list] if args.dependency_list else [])
        resolved=[p.resolve() for p in outputs]
        if len(set(resolved))!=len(resolved) or any(p in paths for p in resolved):raise ValueError('profile output cannot overwrite inputs')
        if any(any(c in str(path) for c in ('\n','\r',';')) for path in paths):raise ValueError('invalid dependency path')
        write_atomic(args.output,header_for(value))
        if args.dependency_list:write_atomic(args.dependency_list,''.join(p.as_posix()+'\n' for p in paths))
        print('TinyRT AOT profile: '+('disabled' if value is None else value['compat_id']));return 0
    except (OSError,ValueError,TypeError,KeyError) as error:parser.exit(1,'TinyRT profile failed: '+str(error)+'\n')

if __name__=='__main__':raise SystemExit(main())
