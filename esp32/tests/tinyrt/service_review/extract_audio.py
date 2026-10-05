from pathlib import Path
import sys
source=Path(sys.argv[1]).read_text(encoding="utf-8")
start=source.index("static esp_err_t i2s_duplex_init(")
end=source.index("/* 手动音频诊断",start)
guard=source.find("static portMUX_TYPE s_audio_guard_mux")
prefix=source[guard:source.index("static esp_err_t pa_gpio_init",guard)] if guard>=0 else ""
Path(sys.argv[2]).write_text(prefix+source[start:end],encoding="utf-8")
