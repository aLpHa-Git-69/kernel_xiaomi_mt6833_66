#!/usr/bin/env python3
"""Replace r2.0 AnyKernel3 payloads with freshly built, validated kernel payloads."""
import argparse
import gzip
import hashlib
import json
import pathlib
import re
import struct
import zipfile

from module_metadata import module_vermagic

TEMPLATE_SHA256 = '60a2008106a6a99011293146aa0b8fee5bff9a5d7fd1c313877bd2380e244f08'


def validate_payload(path, variant):
    info = json.loads((path / 'build-info.json').read_text())
    if info['variant'] != variant:
        raise ValueError('wrong payload variant: ' + str(path))
    if not re.fullmatch(r'[0-9a-f]{40}', info['source_commit']):
        raise ValueError('invalid source commit in payload metadata')
    image = gzip.decompress((path / 'Image.gz').read_bytes())
    if len(image) < 64 or image[56:60] != b'ARM\x64':
        raise ValueError('not an arm64 kernel Image: ' + str(path))
    dtb = (path / 'dtb').read_bytes()
    if len(dtb) < 40 or struct.unpack_from('>II', dtb) != (0xd00dfeed, len(dtb)):
        raise ValueError('invalid merged device tree: ' + str(path))
    modules = path / 'lib/modules'
    order = (modules / 'modules.load').read_text().splitlines()
    if not order or len(order) != len(set(order)):
        raise ValueError('empty or duplicate module load list')
    expected_magic = None
    for name in order:
        if pathlib.PurePosixPath(name).name != name or not name.endswith('.ko'):
            raise ValueError('invalid module name: ' + name)
        data = (modules / name).read_bytes()
        magic = module_vermagic(data, name)
        if not magic.startswith(info['kernel_release'] + ' '):
            raise ValueError('kernel release mismatch: ' + name)
        if expected_magic is not None and magic != expected_magic:
            raise ValueError('module build flags mismatch: ' + name)
        expected_magic = magic
    if set(order) != {p.name for p in modules.glob('*.ko')}:
        raise ValueError('module load list does not cover all packaged modules')
    for provider in ('camellia_aw87559.ko', 'camellia_fs1815.ko'):
        if order.index(provider) >= order.index('mt6833-mt6359p.ko'):
            raise ValueError('speaker provider is ordered after sound card')
    return info


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sukisu-only', type=pathlib.Path, metavar='ANYKERNEL_SH',
                        help='package only SukiSU with this direct-flash anykernel.sh')
    parser.add_argument('--banner', type=pathlib.Path, metavar='BANNER',
                        help='replace the AnyKernel3 banner file with this file')
    parser.add_argument('template', type=pathlib.Path)
    parser.add_argument('payloads', type=pathlib.Path, nargs='+',
                        help='base and sukisu payloads, or only sukisu with --sukisu-only')
    parser.add_argument('output', type=pathlib.Path)
    args = parser.parse_args()
    if hashlib.sha256(args.template.read_bytes()).hexdigest() != TEMPLATE_SHA256:
        raise ValueError('AnyKernel3 template does not match the verified r2.0 release')
    if args.sukisu_only:
        if len(args.payloads) != 1:
            parser.error('--sukisu-only takes exactly one (sukisu) payload')
        sukisu = validate_payload(args.payloads[0], 'sukisu')
        variants = (('sukisu', args.payloads[0]),)
        direct_script = args.sukisu_only.read_text()
        if 'VARIANT=sukisu;' not in direct_script:
            raise ValueError('direct-flash anykernel.sh does not select sukisu')
    else:
        if len(args.payloads) != 2:
            parser.error('expected base and sukisu payloads')
        base = validate_payload(args.payloads[0], 'base')
        sukisu = validate_payload(args.payloads[1], 'sukisu')
        if base['source_commit'] != sukisu['source_commit']:
            raise ValueError('base and SukiSU were built from different source commits')
        variants = (('base', args.payloads[0]), ('sukisu', args.payloads[1]))
        direct_script = None
    banner_data = args.banner.read_bytes() if args.banner else None
    label = 'Moonstone 6.6 ' + ('SukiSU ' if direct_script else '') + \
        sukisu['source_commit'][:8]
    with zipfile.ZipFile(args.template) as template, zipfile.ZipFile(
        args.output, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9
    ) as output:
        for entry in template.infolist():
            if entry.filename.startswith(('base/', 'sukisu/')):
                continue
            data = template.read(entry)
            if entry.filename == 'anykernel.sh':
                text = direct_script if direct_script else data.decode()
                text, count = re.subn(r'^kernel\.string=.*$', 'kernel.string=' + label,
                                     text, flags=re.MULTILINE)
                if count != 1:
                    raise ValueError('unexpected AnyKernel3 properties')
                data = text.encode()
            elif entry.filename == 'banner' and banner_data is not None:
                data = banner_data
            output.writestr(entry, data)
        for variant, path in variants:
            for source in sorted(path.rglob('*')):
                if source.is_file():
                    output.write(source, variant + '/' + source.relative_to(path).as_posix())
        if not direct_script:
          output.writestr('speaker-test.txt', label + '\n\n'
                        'Volume Up: SukiSU-Ultra. Volume Down: base.\n'
                        'After boot, test media, ringtone, call speakerphone and headphones.\n'
                        'Capture dmesg and logcat while the speaker is playing.\n'
                        'AW87559 should report chip ID 0x5a and scene music: 0.\n')
    with zipfile.ZipFile(args.output) as output:
        if output.testzip() is not None:
            raise ValueError('corrupt output archive')
    digest = hashlib.sha256(args.output.read_bytes()).hexdigest()
    args.output.with_suffix(args.output.suffix + '.sha256').write_text(
        digest + '  ' + args.output.name + '\n'
    )
    print(digest + '  ' + args.output.name)


if __name__ == '__main__':
    main()
