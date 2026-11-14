// Minimal ABI test add-on: registers one overlay that shows one text line.
// Built only to check that mingw-w64 (i686) produces what ReShade 6.8.0 (32-bit) expects:
// undecorated exports AddonInit / AddonUninit / NAME / DESCRIPTION, no extra runtime DLLs.
#include <windows.h> // before the ReShade headers: mingw needs __mingw_uuidof declared
#define ImTextureID ImU64
#define IMGUI_DISABLE_INCLUDE_IMCONFIG_H
#include <imgui.h>
#include <reshade.hpp>

extern "C" __declspec(dllexport) const char *NAME = "Watchmen Menu ABI test";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "One text line; used to check the build.";

static void draw(reshade::api::effect_runtime *)
{
	ImGui::TextUnformatted("watchmen_menu ABI test: overlay callback works.", nullptr);
}

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon_module, HMODULE reshade_module)
{
	if (!reshade::register_addon(addon_module, reshade_module))
		return false;
	reshade::register_overlay("ABI test", &draw);
	return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon_module, HMODULE reshade_module)
{
	reshade::unregister_addon(addon_module, reshade_module);
}

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
