# Bash shim for the EIM-installed ESP-IDF v6.0.2 on this machine.
# EIM only ships a PowerShell activation profile; this mirrors the env vars it
# sets (see C:\Espressif\tools\Microsoft.v6.0.2.PowerShell_profile.ps1) so the
# toolchain can be driven from Git Bash too.
#
# Deliberately does NOT set IDF_COMPONENT_LOCAL_STORAGE_URL: EIM points that at
# a local mirror that has none of this project's managed components.
export IDF_PATH="C:/esp/v6.0.2/esp-idf"
export IDF_TOOLS_PATH="C:/Espressif/tools"
# Backslashes here so idf.py's own venv check string-matches sys.executable.
export IDF_PYTHON_ENV_PATH="C:\\Espressif\\tools\\python\\v6.0.2\\venv"
export ESP_ROM_ELF_DIR="C:/Espressif/tools/esp-rom-elfs/20241011/"
export OPENOCD_SCRIPTS="C:/Espressif/tools/openocd-esp32/v0.12.0-esp32-20260424/openocd-esp32/share/openocd/scripts"
export IDF_CCACHE_ENABLE=1
# The component manager reads this and crashes if it is unset.
export ESP_IDF_VERSION="6.0"

# PATH entries must be in MSYS form: a bare "C:" would be read as a separator
# and split every entry in two. MSYS converts them back on the way to Windows
# child processes.
T=/c/Espressif/tools
export PATH="\
$T/ccache/4.12.1/ccache-4.12.1-windows-x86_64:\
$T/cmake/4.0.3/bin:\
$T/ninja/1.12.1:\
$T/idf-exe/1.0.3:\
$T/xtensa-esp-elf/esp-15.2.0_20251204/xtensa-esp-elf/bin:\
$T/riscv32-esp-elf/esp-15.2.0_20251204/riscv32-esp-elf/bin:\
$T/esp32ulp-elf/2.38_20240113/esp32ulp-elf/bin:\
$T/python/v6.0.2/venv/Scripts:\
$PATH"
unset T

# Routed through cmd.exe purely to drop MSYSTEM: idf.py refuses to run when it
# sees that variable, and the MSYS runtime re-injects it into every child
# process, so unsetting it in the shell is not enough.
idf.py() {
    # Backslashes, unquoted: cmd.exe reads a leading forward slash as a switch,
    # and none of these paths contain spaces.
    local py="${IDF_PYTHON_ENV_PATH//\//\\}\\Scripts\\python.exe"
    local script="${IDF_PATH//\//\\}\\tools\\idf.py"
    MSYS_NO_PATHCONV=1 cmd.exe /c "set MSYSTEM=&& $py $script $*"
}
