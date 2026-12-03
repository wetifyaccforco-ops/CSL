/*
 * LangSwitch: system appearance.
 *
 *  - Accent: Windows.UI.ViewManagement.UISettings (IUISettings3::GetColorValue)
 *    through its WinRT ABI, called from C with a hand-declared vtable. The
 *    WinRT entry points are resolved from combase.dll at run time. If WinRT is
 *    unavailable the DWM colorization color is used instead.
 *  - Changes: Windows broadcasts WM_SETTINGCHANGE ("ImmersiveColorSet") and
 *    WM_DWMCOLORIZATIONCOLORCHANGED to top-level windows when the accent or the
 *    theme changes, including automatic accent selection from the wallpaper.
 *    main.c re-reads everything here on those messages.
 *  - Light/dark: HKCU\...\Themes\Personalize\SystemUsesLightTheme (the shell's
 *    theme, the one the taskbar follows), read only.
 *  - High contrast: SPI_GETHIGHCONTRAST and the system colors.
 *  - Reduced motion: SPI_GETCLIENTAREAANIMATION ("Animation effects").
 */
#include "ls_win.h"

#include <objbase.h>
#include <dwmapi.h>
#include <string.h>

/* ---- the slice of WinRT this file needs, declared for C ---- */

typedef HRESULT (WINAPI *ls_RoInitialize)(int type);
typedef void (WINAPI *ls_RoUninitialize)(void);
typedef HRESULT (WINAPI *ls_RoActivateInstance)(void *class_id, void **instance);
typedef HRESULT (WINAPI *ls_WindowsCreateString)(const wchar_t *s, UINT32 len, void **out);
typedef HRESULT (WINAPI *ls_WindowsDeleteString)(void *s);

typedef struct ls_winrt_color { BYTE A, R, G, B; } ls_winrt_color;

enum {   /* Windows.UI.ViewManagement.UIColorType */
    LS_UICOLOR_BACKGROUND = 0, LS_UICOLOR_FOREGROUND = 1,
    LS_UICOLOR_ACCENT_DARK3 = 2, LS_UICOLOR_ACCENT_DARK2 = 3, LS_UICOLOR_ACCENT_DARK1 = 4,
    LS_UICOLOR_ACCENT = 5,
    LS_UICOLOR_ACCENT_LIGHT1 = 6, LS_UICOLOR_ACCENT_LIGHT2 = 7, LS_UICOLOR_ACCENT_LIGHT3 = 8
};

typedef struct ls_IUISettings3 ls_IUISettings3;
typedef struct ls_IUISettings3Vtbl {
    /* IUnknown */
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(ls_IUISettings3 *self, REFIID iid, void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(ls_IUISettings3 *self);
    ULONG (STDMETHODCALLTYPE *Release)(ls_IUISettings3 *self);
    /* IInspectable */
    HRESULT (STDMETHODCALLTYPE *GetIids)(ls_IUISettings3 *self, ULONG *count, IID **iids);
    HRESULT (STDMETHODCALLTYPE *GetRuntimeClassName)(ls_IUISettings3 *self, void **name);
    HRESULT (STDMETHODCALLTYPE *GetTrustLevel)(ls_IUISettings3 *self, int *level);
    /* IUISettings3 */
    HRESULT (STDMETHODCALLTYPE *GetColorValue)(ls_IUISettings3 *self, int type, ls_winrt_color *out);
    HRESULT (STDMETHODCALLTYPE *add_ColorValuesChanged)(ls_IUISettings3 *self, void *handler, INT64 *token);
    HRESULT (STDMETHODCALLTYPE *remove_ColorValuesChanged)(ls_IUISettings3 *self, INT64 token);
} ls_IUISettings3Vtbl;
struct ls_IUISettings3 { const ls_IUISettings3Vtbl *lpVtbl; };

/* {03021BE4-5254-4781-8194-5168F7D06D7B} */
static const IID LS_IID_IUISettings3 = { 0x03021be4, 0x5254, 0x4781, { 0x81, 0x94, 0x51, 0x68, 0xf7, 0xd0, 0x6d, 0x7b } };

static struct {
    HMODULE combase;
    ls_RoUninitialize uninit;
    ls_IUISettings3 *settings;
    bool ro_initialized;
} g_app;

bool ls_appearance_init(void) {
    if (g_app.settings) return true;
    g_app.combase = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!g_app.combase) return false;
    ls_RoInitialize ro_init = (ls_RoInitialize)(void *)GetProcAddress(g_app.combase, "RoInitialize");
    ls_RoActivateInstance activate = (ls_RoActivateInstance)(void *)GetProcAddress(g_app.combase, "RoActivateInstance");
    ls_WindowsCreateString create = (ls_WindowsCreateString)(void *)GetProcAddress(g_app.combase, "WindowsCreateString");
    ls_WindowsDeleteString del = (ls_WindowsDeleteString)(void *)GetProcAddress(g_app.combase, "WindowsDeleteString");
    g_app.uninit = (ls_RoUninitialize)(void *)GetProcAddress(g_app.combase, "RoUninitialize");
    if (!ro_init || !activate || !create || !del || !g_app.uninit) return false;

    HRESULT hr = ro_init(0 /* RO_INIT_SINGLETHREADED */);
    if (SUCCEEDED(hr)) g_app.ro_initialized = true;
    else if (hr != (HRESULT)0x80010106L /* RPC_E_CHANGED_MODE */) return false;

    static const wchar_t cls[] = L"Windows.UI.ViewManagement.UISettings";
    void *name = NULL;
    if (FAILED(create(cls, (UINT32)(sizeof cls / sizeof cls[0] - 1), &name))) return false;
    IUnknown *inst = NULL;
    hr = activate(name, (void **)&inst);
    del(name);
    if (FAILED(hr) || !inst) return false;
    hr = inst->lpVtbl->QueryInterface(inst, &LS_IID_IUISettings3, (void **)&g_app.settings);
    inst->lpVtbl->Release(inst);
    return SUCCEEDED(hr) && g_app.settings;
}

void ls_appearance_shutdown(void) {
    if (g_app.settings) { g_app.settings->lpVtbl->Release(g_app.settings); g_app.settings = NULL; }
    if (g_app.ro_initialized && g_app.uninit) g_app.uninit();
    g_app.ro_initialized = false;
    if (g_app.combase) { FreeLibrary(g_app.combase); g_app.combase = NULL; }
}

static bool ls__ui_color(int type, ls_rgb *out) {
    if (!g_app.settings) return false;
    ls_winrt_color c;
    if (FAILED(g_app.settings->lpVtbl->GetColorValue(g_app.settings, type, &c))) return false;
    out->r = c.R; out->g = c.G; out->b = c.B;
    return true;
}

static ls_rgb ls__mix(ls_rgb a, ls_rgb b, float t) {
    ls_rgb o = { (uint8_t)(a.r + (b.r - a.r) * t + 0.5f), (uint8_t)(a.g + (b.g - a.g) * t + 0.5f),
                 (uint8_t)(a.b + (b.b - a.b) * t + 0.5f) };
    return o;
}

static bool ls__reg_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD *out) {
    DWORD bytes = sizeof *out;
    return RegGetValueW(root, path, name, RRF_RT_REG_DWORD, NULL, out, &bytes) == ERROR_SUCCESS;
}

static ls_rgb ls__colorref(COLORREF c) {
    ls_rgb o = { GetRValue(c), GetGValue(c), GetBValue(c) };
    return o;
}

void ls_appearance_read(ls_appearance *a) {
    memset(a, 0, sizeof *a);

    if (!g_app.settings) ls_appearance_init();
    if (ls__ui_color(LS_UICOLOR_ACCENT, &a->accent)) {
        a->accent_from_winrt = true;
        if (!ls__ui_color(LS_UICOLOR_ACCENT_LIGHT2, &a->accent_light2)) a->accent_light2 = a->accent;
        if (!ls__ui_color(LS_UICOLOR_ACCENT_DARK1, &a->accent_dark1)) a->accent_dark1 = a->accent;
    } else {
        /* Fallback: the DWM colorization color (also the Windows accent). */
        DWORD argb = 0;
        BOOL opaque = FALSE;
        if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque))) {
            a->accent.r = (uint8_t)(argb >> 16); a->accent.g = (uint8_t)(argb >> 8); a->accent.b = (uint8_t)argb;
        } else {
            a->accent = ls__colorref(GetSysColor(COLOR_HIGHLIGHT));
        }
        a->accent_light2 = ls__mix(a->accent, (ls_rgb){ 255, 255, 255 }, 0.45f);
        a->accent_dark1 = ls__mix(a->accent, (ls_rgb){ 0, 0, 0 }, 0.15f);
    }

    DWORD light = 0;
    a->dark = true;
    if (ls__reg_dword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      L"SystemUsesLightTheme", &light))
        a->dark = light == 0;

    HIGHCONTRASTW hc;
    memset(&hc, 0, sizeof hc);
    hc.cbSize = sizeof hc;
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) {
        a->high_contrast = true;
        a->hc_window = GetSysColor(COLOR_WINDOW);
        a->hc_text = GetSysColor(COLOR_WINDOWTEXT);
        a->hc_highlight = GetSysColor(COLOR_HIGHLIGHT);
        a->hc_highlight_text = GetSysColor(COLOR_HIGHLIGHTTEXT);
    }

    BOOL anim = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0)) a->reduced_motion = !anim;
}

ls_palette ls_appearance_palette(const ls_appearance *a) {
    ls_palette p;
    memset(&p, 0, sizeof p);
    p.reduced_motion = a->reduced_motion;
    if (a->high_contrast) {
        p.high_contrast = true;
        p.accent = ls__colorref(a->hc_highlight);
        p.accent_text = ls__colorref(a->hc_highlight_text);
        p.surface = ls__colorref(a->hc_window);
        p.surface_alpha = 255;
        p.text = ls__colorref(a->hc_text);
        p.border = ls__colorref(a->hc_text);
        p.border_alpha = 255;
        return p;
    }
    /* Windows 11 fills accent controls with Accent Light 2 on dark and Accent Dark 1
     * on light backgrounds; the label is black or white, whichever contrasts more. */
    p.accent = a->dark ? a->accent_light2 : a->accent_dark1;
    p.accent_text = ls_text_on(p.accent);
    if (a->dark) {
        p.surface = (ls_rgb){ 32, 32, 32 };
        p.surface_alpha = 196;
        p.text = (ls_rgb){ 255, 255, 255 };
        p.border = (ls_rgb){ 255, 255, 255 };
        p.border_alpha = 28;
    } else {
        p.surface = (ls_rgb){ 243, 243, 243 };
        p.surface_alpha = 204;
        p.text = (ls_rgb){ 0, 0, 0 };
        p.border = (ls_rgb){ 0, 0, 0 };
        p.border_alpha = 24;
    }
    return p;
}
