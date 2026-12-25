#!/usr/bin/env python3
"""Make Unicorn 2.1.1's code buffer writable or executable, never both (from AppleAuthStore's build-sapd.py).

usage: patch-unicorn.py UNICORN-SOURCE-DIRECTORY
"""
import sys
from pathlib import Path


def replace_once(path: Path, old: str, new: str, label: str) -> None:
    text = path.read_text(encoding='utf-8')
    count = text.count(old)
    if count != 1:
        raise SystemExit(f'Unicorn patch anchor mismatch ({label}) in {path}: found {count}, expected 1')
    path.write_text(text.replace(old, new, 1), encoding='utf-8')


def patch_unicorn_ios_wx(src_dir: Path) -> None:
    """Apply fail-closed iOS arm64 strict W^X patches to Unicorn v2.1.1."""
    # 1. osdep.h: iOS returns EINVAL for MAP_JIT and SM8550 has no Apple SPRR.
    replace_once(
        src_dir / 'qemu/include/qemu/osdep.h',
        '#if defined(__APPLE__) && defined(HAVE_PTHREAD_JIT_PROTECT) && (defined(__arm__) || defined(__aarch64__))\n'
        '#define USE_MAP_JIT\n'
        '#endif',
        '#if 0 /* fuxi iOS arm64 strict W^X: no MAP_JIT or Apple SPRR */\n'
        '#define USE_MAP_JIT\n'
        '#endif',
        'osdep.h USE_MAP_JIT',
    )

    translate_all = src_dir / 'qemu/accel/tcg/translate-all.c'
    # 2a. Cap JIT code-gen buffer to 32 MiB on iOS.
    replace_once(
        translate_all,
        '#define DEFAULT_CODE_GEN_BUFFER_SIZE_1 (1 * GiB)',
        '#define DEFAULT_CODE_GEN_BUFFER_SIZE_1 (32 * MiB)',
        'translate-all.c DEFAULT_CODE_GEN_BUFFER_SIZE_1',
    )
    # 2b. Never map RWX simultaneously; start RW and flip RX via mprotect().
    replace_once(
        translate_all,
        '    int prot = PROT_WRITE | PROT_READ | PROT_EXEC;\n'
        '    int flags = MAP_PRIVATE | MAP_ANONYMOUS;',
        '    int prot = PROT_WRITE | PROT_READ;\n'
        '    int flags = MAP_PRIVATE | MAP_ANONYMOUS;',
        'translate-all.c alloc_code_gen_buffer prot',
    )
    # 2c. Unconditionally unlock code-gen buffer before generating a TB.
    replace_once(
        translate_all,
        '#ifdef HAVE_PTHREAD_JIT_PROTECT\n'
        '    tb_exec_unlock(cpu->uc);\n'
        '#endif',
        '    tb_exec_unlock(cpu->uc);',
        'translate-all.c tb_gen_code unlock',
    )
    # 2d. Implement tb_exec_change via strict W^X mprotect(RW <-> RX).
    replace_once(
        translate_all,
        '#if defined(__APPLE__) && defined(HAVE_PTHREAD_JIT_PROTECT) && defined(HAVE_SPRR) && (defined(__arm__) || defined(__aarch64__))\n'
        'static bool tb_exec_is_locked(struct uc_struct *uc)\n'
        '{\n'
        '    return uc->current_executable;\n'
        '}\n'
        '\n'
        'static void tb_exec_change(struct uc_struct *uc, bool executable)\n'
        '{\n'
        '    assert(uc->current_executable == thread_executable());\n'
        '    if (uc->current_executable != executable) {\n'
        '        jit_write_protect(executable);\n'
        '        uc->current_executable = executable;\n'
        '        assert(\n'
        '            executable == thread_executable()\n'
        '        );\n'
        '    }\n'
        '}\n'
        '#else /* not needed on non-Darwin platforms */',
        '#if defined(__APPLE__) && (defined(__arm__) || defined(__aarch64__))\n'
        'static bool tb_exec_is_locked(struct uc_struct *uc)\n'
        '{\n'
        '    return uc->current_executable;\n'
        '}\n'
        '\n'
        'static void tb_exec_change(struct uc_struct *uc, bool executable)\n'
        '{\n'
        '    if (!uc || !uc->tcg_ctx || !uc->tcg_ctx->initial_buffer || !uc->tcg_ctx->initial_buffer_size) {\n'
        '        return;\n'
        '    }\n'
        '    if (uc->current_executable != executable) {\n'
        '        int prot = executable ? (PROT_READ | PROT_EXEC) : (PROT_READ | PROT_WRITE);\n'
        '        if (mprotect(uc->tcg_ctx->initial_buffer, uc->tcg_ctx->initial_buffer_size, prot) == 0) {\n'
        '            uc->current_executable = executable;\n'
        '        }\n'
        '    }\n'
        '}\n'
        '#else /* not needed on non-Darwin platforms */',
        'translate-all.c tb_exec_change',
    )

    # 3. cpu-exec.c: unlock JIT buffer before patching jump target in tb_find().
    replace_once(
        src_dir / 'qemu/accel/tcg/cpu-exec.c',
        '    /* See if we can patch the calling TB. */\n'
        '    if (last_tb) {\n'
        '        tb_add_jump(last_tb, tb_exit, tb);\n'
        '    }',
        '    /* See if we can patch the calling TB. */\n'
        '    if (last_tb) {\n'
        '        tb_exec_unlock(cpu->uc);\n'
        '        tb_add_jump(last_tb, tb_exit, tb);\n'
        '    }',
        'cpu-exec.c tb_find tb_add_jump unlock',
    )


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    patch_unicorn_ios_wx(Path(sys.argv[1]))
