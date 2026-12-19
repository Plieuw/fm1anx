/* fm1anx: a small snprintf for the menu texts (the FM-1 firmware links no printf).
 * Handles %d %u %s %c %% with optional '-', '0', '+' flags and a width. Always NUL-terminates.
 * plieuwski */
#include <stdarg.h>
#include "fm1anx_fmt.h"

int fm1anx_snprintf(char *out, int n, const char *f, ...)
{
    va_list ap;
    int o = 0;
    va_start(ap, f);
#define PUT(ch) do { if (o < n - 1) out[o] = (char)(ch); o++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int left = 0, zero = 0, plus = 0, w = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '+') plus = 1;
            else break;
        }
        while (*f >= '0' && *f <= '9') w = w * 10 + (*f++ - '0');
        char buf[16]; const char *s = buf; int len = 0;
        switch (*f) {
        case 'd': case 'u': {
            long v = *f == 'd' ? (long)va_arg(ap, int) : (long)va_arg(ap, unsigned);
            unsigned long u = (unsigned long)(v < 0 ? -v : v);
            char t[12]; int k = 0;
            do t[k++] = (char)('0' + u % 10); while ((u /= 10) && k < 11);
            if (v < 0) buf[len++] = '-'; else if (plus) buf[len++] = '+';
            int digits = k;
            if (zero && !left) while (len + digits < w) { buf[len++] = '0'; digits++; }
            while (k) buf[len++] = t[--k];
            buf[len] = 0;
            break;
        }
        case 's': s = va_arg(ap, const char *); if (!s) s = ""; while (s[len]) len++; break;
        case 'c': buf[0] = (char)va_arg(ap, int); buf[1] = 0; len = 1; break;
        case '%': buf[0] = '%'; buf[1] = 0; len = 1; break;
        case 0: f--; buf[0] = 0; break;
        default: buf[0] = *f; buf[1] = 0; len = 1; break;
        }
        if (!left) for (int i = len; i < w; i++) PUT(' ');
        for (int i = 0; i < len; i++) PUT(s[i]);
        if (left) for (int i = len; i < w; i++) PUT(' ');
    }
#undef PUT
    if (n > 0) out[o < n - 1 ? o : n - 1] = 0;
    va_end(ap);
    return o;
}
