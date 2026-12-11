/* La manette clavier (le service korin-padkeys, Réglages › Manette onglet Clavier, libkorin-gamepad) : son
 * identité, les noms des boutons et des touches de ~/.config/korin/gamepad.ini [keyboard] (comme le
 * /etc/gamepad.ini de Korin OS). */
#pragma once
#include <glib.h>
#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <string.h>

#define KORIN_PADKEYS_NAME "Manette clavier Korin"
#define KORIN_PADKEYS_VENDOR 0x1209    /* (pid.codes : un identifiant à nous, que SDL ne prend pour rien d'autre) */
#define KORIN_PADKEYS_PRODUCT 0x4b4f
#define KORIN_PADKEYS_VERSION 0x0001
/* sa ligne pour SDL (ses boutons : SOUTH EAST NORTH WEST TL TR SELECT START MODE THUMBL THUMBR ; ses axes :
 * X Y Z RX RY RZ ; le chapeau 0) */
#define KORIN_PADKEYS_SDL                                                                                              \
    "0300000009120000" "4f4b000001000000," KORIN_PADKEYS_NAME ",a:b0,b:b1,x:b3,y:b2,leftshoulder:b4,"                  \
    "rightshoulder:b5,back:b6,start:b7,guide:b8,leftstick:b9,rightstick:b10,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,"        \
    "dpright:h0.2,lefttrigger:a2,righttrigger:a5,leftx:a0,lefty:a1,rightx:a3,righty:a4,platform:Linux,"
#define KORIN_PADKEYS_NB 17

/* les boutons, dans l'ordre des bits PAD_* : nom du fichier, libellé, touche de départ (HIDManager) */
static const char *const korin_padkeys_buttons[KORIN_PADKEYS_NB] = {
    "up", "down", "left", "right", "a", "b", "x", "y", "l", "r", "l2", "r2", "select", "start", "l3", "r3", "home",
};
static const char *const korin_padkeys_defaults[KORIN_PADKEYS_NB] = {
    "up", "down", "left", "right", "a", "b", "x", "y", "l", "r", "none", "none", "backspace", "enter", "none", "none",
    "none",
};

/* les touches nommées (les lettres et les chiffres : eux-mêmes ; les autres : « kNNN », le code evdev) */
static const struct {
    const char *name;
    int code;
} korin_padkeys_named[] = {
    { "up", KEY_UP }, { "down", KEY_DOWN }, { "left", KEY_LEFT }, { "right", KEY_RIGHT }, { "enter", KEY_ENTER },
    { "backspace", KEY_BACKSPACE }, { "space", KEY_SPACE }, { "tab", KEY_TAB }, { "escape", KEY_ESC },
    { "lshift", KEY_LEFTSHIFT }, { "rshift", KEY_RIGHTSHIFT }, { "lctrl", KEY_LEFTCTRL }, { "rctrl", KEY_RIGHTCTRL },
    { "lalt", KEY_LEFTALT }, { "ralt", KEY_RIGHTALT }, { "prtsc", KEY_SYSRQ }, { "pause", KEY_PAUSE },
    { "a", KEY_A }, { "b", KEY_B }, { "c", KEY_C }, { "d", KEY_D }, { "e", KEY_E }, { "f", KEY_F }, { "g", KEY_G },
    { "h", KEY_H }, { "i", KEY_I }, { "j", KEY_J }, { "k", KEY_K }, { "l", KEY_L }, { "m", KEY_M }, { "n", KEY_N },
    { "o", KEY_O }, { "p", KEY_P }, { "q", KEY_Q }, { "r", KEY_R }, { "s", KEY_S }, { "t", KEY_T }, { "u", KEY_U },
    { "v", KEY_V }, { "w", KEY_W }, { "x", KEY_X }, { "y", KEY_Y }, { "z", KEY_Z }, { "0", KEY_0 }, { "1", KEY_1 },
    { "2", KEY_2 }, { "3", KEY_3 }, { "4", KEY_4 }, { "5", KEY_5 }, { "6", KEY_6 }, { "7", KEY_7 }, { "8", KEY_8 },
    { "9", KEY_9 },
};

/* nom -> code evdev (0 : aucune) */
static inline int
korin_padkeys_code (const char *name)
{
    if (!name || !*name || !strcmp (name, "none"))
        return 0;
    for (size_t i = 0; i < G_N_ELEMENTS (korin_padkeys_named); i++)
        if (!strcmp (korin_padkeys_named[i].name, name))
            return korin_padkeys_named[i].code;
    if (name[0] == 'k' && g_ascii_isdigit (name[1]))
        return atoi (name + 1);
    return 0;
}

/* code evdev -> nom (à libérer) */
static inline char *
korin_padkeys_name (int code)
{
    if (code <= 0)
        return g_strdup ("none");
    for (size_t i = 0; i < G_N_ELEMENTS (korin_padkeys_named); i++)
        if (korin_padkeys_named[i].code == code)
            return g_strdup (korin_padkeys_named[i].name);
    return g_strdup_printf ("k%d", code);
}

static inline char *
korin_padkeys_file (void)
{
    return g_build_filename (g_get_user_config_dir (), "korin", "gamepad.ini", NULL);
}
