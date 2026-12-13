# Sousaplug authorized build, test, and validation recipes

default:
    @just --list

# Configure a preset (mac-arm64, win-x64, linux-x64)
configure PRESET:
    cmake --preset {{PRESET}}

# Build a preset (mac-arm64-release, win-x64-release, linux-x64-release)
build PRESET TARGET="":
    cmake --build --preset {{PRESET}} {{ if TARGET != "" { "--target " + TARGET } else { "" } }}

# Run unit tests for a preset
test PRESET:
    ctest --preset {{PRESET}}

# Verify a .yui document with yup_yui_tool
yui-verify TOOL FILE:
    "{{TOOL}}" verify "{{FILE}}"

# Lint a .yui document strictly
yui-lint TOOL FILE:
    "{{TOOL}}" lint --strict "{{FILE}}"

# Render a .yui document headlessly to PNG
yui-render TOOL FILE OUT SIZE="900x560":
    "{{TOOL}}" render "{{FILE}}" --output "{{OUT}}" --size "{{SIZE}}"

# Validate a VST3 plugin with pluginval
validate-vst3 PLUGIN_PATH STRICTNESS="5":
    pluginval --validate-in-process --strictness-level {{STRICTNESS}} --validate "{{PLUGIN_PATH}}"
