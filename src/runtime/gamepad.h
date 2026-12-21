/* The controller as Stonekeep's keyboard and mouse. Fixed: the left stick and the d-pad are the arrow keys (step
 * forward and back, turn left and right on the grid), the right stick moves the mouse cursor, and in the game's menus
 * the left stick does too. Remappable: the mouse buttons (X, A), Esc (Start, the game's menu), and Space and Enter,
 * which the game's speech reads (skip, pause) and no button presses by default. No Windows calls: present_pad.c and
 * present_pad_sdl.c read the controller. */
#ifndef SK_GAMEPAD_H
#define SK_GAMEPAD_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SK_PAD_NONE,
    SK_PAD_A,
    SK_PAD_B,
    SK_PAD_X,
    SK_PAD_Y,
    SK_PAD_LB,
    SK_PAD_RB,
    SK_PAD_LT,
    SK_PAD_RT,
    SK_PAD_BACK,
    SK_PAD_START,
    SK_PAD_LS,
    SK_PAD_RS,
    SK_PAD_CONTROL_COUNT
} sk_pad_control_t;

typedef enum {
    SK_PAD_ACT_LEFT_CLICK,
    SK_PAD_ACT_RIGHT_CLICK,
    SK_PAD_ACT_SKIP,
    SK_PAD_ACT_ESCAPE,
    SK_PAD_ACT_ENTER,
    SK_PAD_ACT_HIGHLIGHT, /* held: Item Highlight; the game never sees it */
    SK_PAD_ACT_COUNT
} sk_pad_action_t;

typedef struct {
    const char* key;   /* settings.ini, [input] */
    const char* name;  /* launcher text */
    sk_pad_control_t default_control;
    int mouse_button;  /* 1 left, 2 right; 0: a key */
    int scancode;      /* set 1 */
} sk_pad_action_info_t;

extern const sk_pad_action_info_t sk_pad_actions[SK_PAD_ACT_COUNT];
extern const char* const sk_pad_control_keys[SK_PAD_CONTROL_COUNT];   /* "none", "a", ... */
extern const char* const sk_pad_control_names[SK_PAD_CONTROL_COUNT];  /* "Not bound", "A", ... */
/* The control a settings value names; -1 when it names none. */
int sk_pad_control_from_key(const char* key);

typedef struct {
    int enabled;
    float stick_deadzone;    /* 0..1 of the stick's travel */
    float trigger_threshold; /* 0..1: a trigger presses past it and lets go below two thirds of it */
    float cursor_speed;      /* 1.0: the default speed */
    int bind[SK_PAD_ACT_COUNT];
} sk_pad_config_t;

void sk_pad_config_defaults(sk_pad_config_t* c);

/* What the controller reads: sticks -1..1 with y down, triggers 0..1, XInput's button bits. */
typedef struct {
    float lx, ly, rx, ry, lt, rt;
    unsigned buttons;
    int menu;  /* the game is in one of its menus */
} sk_pad_input_t;

enum { SK_PAD_BIT_UP = 1, SK_PAD_BIT_DOWN = 2, SK_PAD_BIT_LEFT = 4, SK_PAD_BIT_RIGHT = 8, SK_PAD_BIT_START = 0x10,
       SK_PAD_BIT_BACK = 0x20, SK_PAD_BIT_LS = 0x40, SK_PAD_BIT_RS = 0x80, SK_PAD_BIT_LB = 0x100,
       SK_PAD_BIT_RB = 0x200, SK_PAD_BIT_A = 0x1000, SK_PAD_BIT_B = 0x2000, SK_PAD_BIT_X = 0x4000,
       SK_PAD_BIT_Y = 0x8000 };

enum { SK_SC_UP = 0xE048, SK_SC_DOWN = 0xE050, SK_SC_LEFT = 0xE04B, SK_SC_RIGHT = 0xE04D, SK_SC_SPACE = 0x39,
       SK_SC_ESCAPE = 0x01, SK_SC_ENTER = 0x1C };

typedef struct {
    int stick_dir;       /* 0 none, else 1 + the arrow's index (up, down, left, right) */
    int arrows;          /* bits of the arrows sent down */
    int lt, rt;          /* the triggers, with hysteresis */
    int actions;         /* bits of the actions sent down */
    int mouse_buttons;
    int stick_locked;    /* the left stick was a cursor in a menu: it steers again once it has been let go */
} sk_pad_state_t;

#define SK_PAD_MAX_KEYS 16
typedef struct {
    int key_count;
    struct {
        int scancode, down;
    } key[SK_PAD_MAX_KEYS];
    int mouse_buttons; /* 1 left, 2 right */
    double dx, dy;     /* the cursor's move, in frame pixels */
} sk_pad_output_t;

/* One step: `in` NULL when there is no controller or the window is not in front, which lets everything go. The
 * cursor moves by `seconds` of elapsed time, so its speed is the same at any frame rate. */
void sk_pad_update(sk_pad_state_t* s, const sk_pad_config_t* c, const sk_pad_input_t* in, double seconds,
                   int frame_w, sk_pad_output_t* out);

/* Past the radial deadzone, rescaled to 0..1 beyond it. */
void sk_pad_radial(float x, float y, float deadzone, float* out_x, float* out_y);

/* The cursor's speed at full tilt of the right stick, in pixels of a 320-wide picture per second. */
double sk_pad_cursor_speed(float magnitude, float speed);

/* View and Menu held together, the second just pressed: the F10 menu's button chord, for a controller without a
 * keyboard (Steam Deck in Gaming Mode). */
int sk_pad_menu_chord(unsigned previous, unsigned buttons);

/* Whose names the controller's buttons carry. */
typedef enum { SK_PAD_FAMILY_XBOX, SK_PAD_FAMILY_PLAYSTATION, SK_PAD_FAMILY_DECK, SK_PAD_FAMILY_COUNT } sk_pad_family_t;
typedef enum { SK_PAD_KIND_OTHER, SK_PAD_KIND_XBOX, SK_PAD_KIND_PLAYSTATION } sk_pad_kind_t;
sk_pad_family_t sk_pad_family_of(sk_pad_kind_t kind, unsigned vendor, unsigned product, const char* name);
const char* sk_pad_family_name(int family);
/* The label on the button ("LB", "L1", "Cross"), in English; "" for none. */
const char* sk_pad_button_name(int family, int control);

/* The last device used on purpose: a key, a mouse button or a real move of the mouse, or a button, trigger or stick of
 * the controller going past its deadzone by a margin, so a drifting stick or a nudged mouse does not switch. */
#define SK_INPUT_MOUSE_PIXELS 24
#define SK_INPUT_MOUSE_WINDOW_MS 250u
#define SK_INPUT_STICK_MARGIN 0.2f
typedef struct {
    int pad; /* 1: the controller */
    int mouse_distance, mouse_seen, mouse_x, mouse_y;
    unsigned mouse_ms;
    unsigned buttons;
    int axis_on[6];
} sk_input_device_t;
/* Each returns 1 when the device changed. */
int sk_input_keyboard(sk_input_device_t* d);
int sk_input_mouse_move(sk_input_device_t* d, int x, int y, unsigned now_ms);
int sk_input_pad(sk_input_device_t* d, const sk_pad_input_t* in, const sk_pad_config_t* c);

#ifdef __cplusplus
}
#endif

#endif
