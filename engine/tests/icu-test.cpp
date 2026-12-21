#include <cstdio>
#include <unicode/ustring.h>
#include <unicode/utypes.h>

int main()
{
    UChar src[64];
    UChar dst[64];
    char out[64];
    UErrorCode status = U_ZERO_ERROR;

    u_uastrcpy(src, "blackberry");
    u_strToUpper(dst, 64, src, -1, "", &status);
    u_austrcpy(out, dst);
    std::printf("icu=%s status=%s\n", out, u_errorName(status));
    return U_SUCCESS(status) ? 0 : 1;
}
