// Stand-in for shadPS4's core/emulator_settings.h: the settings the shader recompiler reads.
#pragma once
struct Ps4ShaderSettings {
    bool IsDumpShaders() const { return false; }
    bool IsInlineFetchShader() const { return false; }
    bool IsDirectMemoryAccessEnabled() const { return false; }
};
inline Ps4ShaderSettings& Ps4ShaderSettingsInstance() {
    static Ps4ShaderSettings s;
    return s;
}
#define EmulatorSettings (Ps4ShaderSettingsInstance())
