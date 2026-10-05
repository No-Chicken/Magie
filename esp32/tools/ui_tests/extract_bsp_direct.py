"""Extract production BSP direct helpers without substituting their bodies."""
import pathlib
import sys

source = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
begin = source.index("static atomic_bool s_direct_enabled")
end = source.index("#if CONFIG_TINYRT_PERFORMANCE && !BSP_LCD_TEAR_TE_SYNC", begin)
output = pathlib.Path(sys.argv[2])
output.parent.mkdir(parents=True, exist_ok=True)
output.write_text(source[begin:end], encoding="utf-8")
