"""
PlatformIO pre-build script: idempotent M5GFX 0.2.24 Cardputer-Adv board-detect guard.

When Cardputer-Adv cold-boots with Scout Cap v1.0 seated on the 14-pin top
header, GPIO 5 and GPIO 6 idle HIGH ((result & 3) == 3). M5GFX 0.2.24 probes
I2C addresses 0x40/0x41 on GPIO 5/6 for M5VAMeter and overwrites `result` with
the boolean probe outcome (0), wiping bits 2..3 (G8/G9) and misidentifying
Cardputer-Adv (board_M5CardputerADV) as legacy K126 (board_M5Cardputer).

Replacing that assignment with a dedicated `bool is_vameter` preserves `result`
so M5.getBoard() deterministically resolves to board_M5CardputerADV.
"""

from pathlib import Path
import re

VAMETER_BUG_RE = re.compile(
    r"(m5gfx::i2c::i2c_temporary_switcher_t\s+backup_i2c_setting\(\s*1\s*,\s*GPIO_NUM_5\s*,\s*GPIO_NUM_6\s*\);\r?\n"
    r"\s*)result(\s*=\s*\(m5gfx::i2c::transactionWrite\(\s*1\s*,\s*0x40\s*,\s*nullptr\s*,\s*0\s*\)\.has_value\(\)\r?\n"
    r"\s*&&\s*m5gfx::i2c::transactionWrite\(\s*1\s*,\s*0x41\s*,\s*nullptr\s*,\s*0\s*\)\.has_value\(\)\);\r?\n"
    r"\s*backup_i2c_setting\.restore\(\);\r?\n"
    r"\s*if\s*\(\s*)result(\s*\)\s*\{\r?\n"
    r"\s*board\s*=\s*board_t::board_M5VAMeter;)"
)


def patch_m5gfx_file(m5gfx_cpp: Path) -> bool:
    if not m5gfx_cpp.is_file():
        return False
    text = m5gfx_cpp.read_text(encoding="utf-8", errors="replace")
    if "bool is_vameter =" in text:
        return False
    new_text, count = VAMETER_BUG_RE.subn(
        r"\1bool is_vameter\2is_vameter\3", text, count=1
    )
    if count == 1 and new_text != text:
        m5gfx_cpp.write_text(new_text, encoding="utf-8")
        print(f"[patch_m5gfx_adv] patched {m5gfx_cpp} (preserved board_M5CardputerADV)")
        return True
    return False


def run_for_libdeps(libdeps_root: Path, pioenv: str = "") -> None:
    if not libdeps_root.is_dir():
        return
    candidates: list[Path] = []
    if pioenv:
        candidates.append(libdeps_root / pioenv / "M5GFX" / "src" / "M5GFX.cpp")
    for sub in sorted(libdeps_root.glob("*/M5GFX/src/M5GFX.cpp")):
        if sub not in candidates:
            candidates.append(sub)
    for cand in candidates:
        patch_m5gfx_file(cand)


try:
    Import("env")  # type: ignore[name-defined]
    _libdeps = Path(env.subst("$PROJECT_LIBDEPS_DIR"))  # type: ignore[name-defined]
    _pioenv = env.subst("$PIOENV")  # type: ignore[name-defined]
    run_for_libdeps(_libdeps, _pioenv)
except NameError:
    if __name__ == "__main__":
        _proj = Path(__file__).resolve().parent.parent
        run_for_libdeps(_proj / ".pio" / "libdeps")
