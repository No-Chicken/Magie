#!/usr/bin/env python3
"""Generate firmware trust from public keys only; never provision device secrets."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile

DEVELOPMENT_PUBLIC = bytes.fromhex(
    '046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296'
    '4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5')


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f'duplicate JSON key: {key}')
        result[key] = value
    return result


def read_keys(*, manifest=None, public_key=None, key_id=1, app_prefix='',
              allow_development_key=False):
    if manifest and public_key:
        raise ValueError('choose one trust manifest or legacy public key')
    dependencies = []
    if manifest:
        manifest = Path(manifest).resolve()
        data = json.loads(manifest.read_text(encoding='utf-8'), object_pairs_hook=unique_object)
        if not isinstance(data, dict) or set(data) != {'keys'} or not isinstance(data['keys'], list):
            raise ValueError('manifest fields must contain only a keys array')
        entries, base = data['keys'], manifest.parent
        dependencies.append(manifest)
    elif public_key:
        entries = [{'key_id': key_id, 'public_key': str(public_key), 'app_id_prefix': app_prefix}]
        base = Path.cwd()
    else:
        entries, base = [], Path.cwd()
    if len(entries) > 8:
        raise ValueError('trust manifest permits at most eight key records')
    keys, seen = [], set()
    for entry in entries:
        required = {'key_id', 'public_key', 'app_id_prefix'}
        if not isinstance(entry, dict) or not required <= entry.keys() or entry.keys() - required - {'enabled','aot_authority'}:
            raise ValueError('key fields require key_id, public_key, app_id_prefix; enabled and aot_authority are optional')
        ident, prefix = entry['key_id'], entry['app_id_prefix']
        if type(ident) is not int or not 0 <= ident <= 0xffffffff:
            raise ValueError('key ID must be a uint32 integer')
        if ident in seen:
            raise ValueError('duplicate key ID')
        seen.add(ident)
        if not isinstance(prefix, str) or not re.fullmatch(r'[a-z0-9._-]{0,31}', prefix):
            raise ValueError('app prefix must be canonical app ID text, at most 31 ASCII bytes')
        if type(entry.get('enabled', True)) is not bool:
            raise ValueError('enabled must be a boolean')
        authority=entry.get('aot_authority','none')
        if authority not in ('none','release','development'):
            raise ValueError('aot_authority must be none, release or development')
        if not isinstance(entry['public_key'], str) or not entry['public_key']:
            raise ValueError('public_key must be a nonempty file path')
        if not entry.get('enabled', True):
            continue
        path = (base / entry['public_key']).resolve()
        if any(char in str(path) for char in ('\n', '\r', ';')):
            raise ValueError('public key path cannot contain newline or semicolon')
        raw = path.read_bytes()
        if len(raw) != 65 or raw[0] != 4:
            raise ValueError('public key must be 65-byte uncompressed SEC1 P-256')
        from cryptography.hazmat.primitives.asymmetric import ec
        try:
            ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), raw)
        except ValueError as error:
            raise ValueError('invalid P-256 public point') from error
        if raw == DEVELOPMENT_PUBLIC and not allow_development_key:
            raise ValueError('public development key requires TINYRT_ALLOW_DEVELOPMENT_KEY=ON')
        if raw == DEVELOPMENT_PUBLIC and authority=='release':
            raise ValueError('public development key can never have release AOT authority')
        dependencies.append(path)
        keys.append((ident, prefix, raw, authority))
    return keys, dependencies


COMMUNITY_PUBLIC_SHA256 = '2601aeb3d7e1f9d58a377264a60517171ecd5f3a2e81c8f30abdf5fc0a0db7f1'

def require_community_trust(keys, public_key):
    """S31 releases trust exactly the pinned community key and no public demo key."""
    raw = Path(public_key).read_bytes()
    if len(raw) != 65 or hashlib.sha256(raw).hexdigest() != COMMUNITY_PUBLIC_SHA256:
        raise ValueError('community public-key identity mismatch')
    if keys != [(100, '', raw, 'release')]:
        raise ValueError('S31 trust must contain only community key 100 with unrestricted release authority')

def header_for(keys):
    lines = ['/* Generated TinyRT public trust; do not edit. */', '#include "tinyrt_package.h"',
             f'#define TINYRT_TRUSTED_KEY_COUNT {len(keys)}']
    if not keys:
        lines.append('static const tinyrt_package_trusted_key_t *const tinyrt_trusted_keys=0;')
    else:
        lines.append('static const tinyrt_package_trusted_key_t tinyrt_trusted_keys[]={')
        for ident, prefix, raw, authority in keys:
            value = ','.join(f'0x{byte:02x}' for byte in raw)
            lines.append(f'{{.key_id={ident}u,.public_key={{{value}}},.app_id_prefix="{prefix}",.aot_authority=TINYRT_AOT_AUTHORITY_{authority.upper()}}},')
        lines.append('};')
    return '\n'.join(lines) + '\n'


def render_trust_header(**kwargs):
    keys, _ = read_keys(**kwargs)
    return header_for(keys)


def write_atomic(path, content):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', newline='\n',
                                         dir=path.parent, delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(content)
        os.replace(temporary, path)
    finally:
        if temporary and temporary.exists():
            temporary.unlink()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument('--manifest', type=Path)
    choice.add_argument('--public-key', type=Path)
    parser.add_argument('--key-id', type=int, default=1)
    parser.add_argument('--app-prefix', default='')
    parser.add_argument('--allow-development-key', action='store_true')
    parser.add_argument('--require-community-public-key', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--dependency-list', type=Path)
    args = parser.parse_args(argv)
    try:
        keys, paths = read_keys(manifest=args.manifest, public_key=args.public_key,
                               key_id=args.key_id, app_prefix=args.app_prefix,
                               allow_development_key=args.allow_development_key)
        if args.require_community_public_key:
            require_community_trust(keys, args.require_community_public_key)
            paths.append(args.require_community_public_key.resolve())
        outputs = [args.output] + ([args.dependency_list] if args.dependency_list else [])
        resolved = [path.resolve() for path in outputs]
        if len(set(resolved)) != len(resolved) or any(path in paths for path in resolved):
            raise ValueError('outputs cannot overwrite trust inputs or each other')
        write_atomic(args.output, header_for(keys))
        if args.dependency_list:
            write_atomic(args.dependency_list, ''.join(path.as_posix() + '\n' for path in paths))
        print(f'TinyRT: {len(keys)} active application signing authorities')
        return 0
    except (ValueError, OSError) as error:
        parser.exit(1, f'TinyRT trust configuration failed: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
