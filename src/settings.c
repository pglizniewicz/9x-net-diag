/*
 * The settings of NetDiag in HKEY_CURRENT_USER. See settings.h.
 */
#include "settings.h"

int set_shares(void)
{
    HKEY k;
    DWORD type, v = 0, len = sizeof(v);
    LONG r;

    if (RegOpenKeyExA(HKEY_CURRENT_USER, SET_KEY, 0, KEY_READ, &k)
        != ERROR_SUCCESS)
        return SET_ASK;
    r = RegQueryValueExA(k, SET_SHARES, NULL, &type, (BYTE *)&v, &len);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_DWORD || len != sizeof(v))
        return SET_ASK;
    return v != 0 ? 1 : 0;
}

int set_shares_put(int v)
{
    HKEY k;
    DWORD disp, d = v ? 1 : 0;
    LONG r;

    if (v == SET_ASK) {
        if (RegOpenKeyExA(HKEY_CURRENT_USER, SET_KEY, 0, KEY_SET_VALUE, &k)
            != ERROR_SUCCESS)
            return 1;           /* no key, no value */
        r = RegDeleteValueA(k, SET_SHARES);
        RegCloseKey(k);
        return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
    }
    if (RegCreateKeyExA(HKEY_CURRENT_USER, SET_KEY, 0, NULL,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k,
                        &disp) != ERROR_SUCCESS)
        return 0;
    r = RegSetValueExA(k, SET_SHARES, 0, REG_DWORD, (const BYTE *)&d,
                       sizeof(d));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
