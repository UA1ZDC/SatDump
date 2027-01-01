#!/usr/bin/env python3
"""Offline FY-3 regression with SatDump's own generic Viterbi kernel and libcorrect.

Run under Linux/WSL with Python 3, Git, GCC and G++. The test needs neither
SatDump installation nor SDR/GPU hardware. The only substitutes are the
module's transport, logging and VOLK dispatch (no optimized kernel selected).
"""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
REPO = (Path(sys.argv[1]) if len(sys.argv) > 1 else HERE.parents[1]).resolve()
REV = 'HEAD'
PLUGIN = 'plugins/fengyun3_support/fengyun3'
CORE = 'src-core'
FLAGS = ['-O1', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
SOURCE = HERE if (HERE / 'fy3_sync.h').is_file() else REPO / PLUGIN


def prepare(tmp):
    git = ['git', '-c', f'safe.directory={REPO}', '-C', REPO]
    # Extract the selected revision without a checkout or touching the index.
    paths = sp.check_output([*git, 'ls-tree', '-r', '--name-only', REV, '--',
                             f'{CORE}/common/codings', f'{CORE}/libs/correct',
                             f'{PLUGIN}/diff.h', f'{PLUGIN}/diff.cpp'], text=True).splitlines()
    with sp.Popen([*git, 'cat-file', '--batch'], stdin=sp.PIPE, stdout=sp.PIPE) as cat:
        for path in paths:
            cat.stdin.write(f'{REV}:{path}\n'.encode())
            cat.stdin.flush()
            _, kind, size = cat.stdout.readline().split()
            assert kind == b'blob'
            dest = tmp / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(cat.stdout.read(int(size)))
            assert cat.stdout.read(1) == b'\n'
        cat.stdin.close()
        assert cat.wait() == 0

    (tmp / 'volk').mkdir()
    (tmp / 'volk/volk_alloc.hh').write_text('#pragma once\n#include <vector>\nnamespace volk { using std::vector; }\n')
    (tmp / 'volk/volk_typedefs.h').touch()
    (tmp / 'volk/volk.h').write_text('''#pragma once
struct volk_func_desc { int n_impls = 0; const char **impl_names = nullptr; };
inline volk_func_desc volk_8u_x4_conv_k7_r2_8u_get_func_desc() { return {}; }
#define volk_8u_x4_conv_k7_r2_8u_manual(...) abort()
''')
    (tmp / 'logger.h').touch()
    module = (SOURCE / 'module_fengyun_ahrpt_decoder.cpp').read_text()
    start = module.index('    void FengyunAHRPTDecoderModule::process()')
    end = module.index('    nlohmann::json FengyunAHRPTDecoderModule::getModuleStats()', start)
    (tmp / 'process.inc').write_text(module[start:end])


def main():
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        prepare(tmp)
        env = dict(os.environ, TMPDIR=name, UBSAN_OPTIONS='halt_on_error=1', ASAN_OPTIONS='halt_on_error=1')
        c_files = sorted((tmp / CORE / 'libs/correct/reed-solomon').glob('*.c'))
        sp.run(['gcc', *FLAGS, '-c', *c_files], check=True, env=env, cwd=tmp)
        sp.run(['g++', '-std=c++17', *FLAGS, '-no-pie', '-I.', f'-I{CORE}', f'-I{PLUGIN}',
                f'-I{SOURCE}', HERE / 'test_fy.cpp', *tmp.glob('*.o'), '-o', 'test_fy'], check=True, env=env, cwd=tmp)
        sp.run(['./test_fy'], check=True, env=env, cwd=tmp, timeout=90)


if __name__ == '__main__':
    main()
