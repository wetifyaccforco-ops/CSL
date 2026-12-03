/*
 * CSL design tokens: the one place for type, icon sizes, spacing, radii,
 * opacity and timing shared by the Dynamic Island, the correction surfaces
 * and the settings window. Lengths are DIP at 100% interface scale.
 *
 * Typeface: Vazirmatn (static weights, embedded). Icons: Hugeicons Stroke
 * Rounded (subset font, embedded; see ls_icons.h). Accent: the Windows accent.
 */
#ifndef LS_DESIGN_H
#define LS_DESIGN_H

/* ---- type: Vazirmatn weights by role ---- */
typedef enum ls_type_role {
    LS_TYPE_BODY = 0,       /* Regular 400: body and secondary text */
    LS_TYPE_CONTROL,        /* Medium 500: controls and labels */
    LS_TYPE_LABEL,          /* SemiBold 600: language segments, section headings */
    LS_TYPE_HEADING,        /* Bold 700: major headings */
    LS_TYPE_COUNT
} ls_type_role;

#define LS_TEXT_CAPTION      12.0f
#define LS_TEXT_BODY         13.0f
#define LS_TEXT_CONTROL      13.0f
#define LS_TEXT_LABEL        14.0f   /* language segments (active island) */
#define LS_TEXT_LABEL_IDLE   11.0f   /* language label (compact idle indicator, SemiBold) */
#define LS_TEXT_PREVIEW      15.0f   /* corrected text in a suggestion */
#define LS_TEXT_SECTION      14.0f
#define LS_TEXT_TITLE        22.0f

/* ---- icons ---- */
#define LS_ICON_SMALL        14.0f
#define LS_ICON_MEDIUM       18.0f
#define LS_ICON_LARGE        20.0f

/* ---- spacing and radii ---- */
#define LS_SPACE_1            4.0f
#define LS_SPACE_2            8.0f
#define LS_SPACE_3           12.0f
#define LS_SPACE_4           16.0f
#define LS_SPACE_6           24.0f
#define LS_RADIUS_CONTROL     6.0f
#define LS_RADIUS_CARD        8.0f
#define LS_BUTTON_HEIGHT     28.0f

/* ---- opacity ---- */
#define LS_OPACITY_IDLE       0.65f  /* island surface, idle */
#define LS_OPACITY_ACTIVE     0.97f  /* island surface, open */
#define LS_OPACITY_MUTED      0.62f  /* secondary text */
#define LS_OPACITY_DISABLED   0.38f
#define LS_OPACITY_HOVER      0.10f  /* wash over a hovered control */
#define LS_OPACITY_PRESSED    0.18f
#define LS_OPACITY_BORDER     0.12f
#define LS_TEXT_MIN_ALPHA     0.92f  /* labels never fade below this with the surface */

/* ---- timing (seconds) ---- */
#define LS_DURATION_ISLAND    0.18f
#define LS_DURATION_PILL      0.22f
#define LS_DURATION_SURFACE   0.20f
#define LS_FEEDBACK_SECONDS   1.0f

/* ---- correction surfaces ---- */
#define LS_SUGGEST_MIN_W    300.0f
#define LS_SUGGEST_MAX_W    360.0f

#endif /* LS_DESIGN_H */
