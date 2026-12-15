#include <stdio.h>
#include <math.h>
int main(int argc, char **argv)
{
    static float z[200 * 134];
    FILE *fp = fopen(argv[1], "rb");
    if (!fp || fread(z, 4, 200 * 134, fp) != 200 * 134) return 1;
    float mn = 1e9, mx = -1e9;
    for (int i = 0; i < 200 * 134; i++) if (!isnan(z[i])) { if (z[i] < mn) mn = z[i]; if (z[i] > mx) mx = z[i]; }
    printf("min %.3f max %.3f  (chars: 0-9 = 10mm steps above min, A.. = 100mm+ in 10mm)\n", mn, mx);
    for (int j = 133; j >= 0; j -= 3) {
        for (int i = 0; i < 200; i += 2) {
            float v = z[j * 200 + i];
            if (isnan(v)) { putchar('?'); continue; }
            int k = (int)((v - mn) / 0.01f);
            putchar(k < 10 ? '0' + k : (k < 36 ? 'A' + k - 10 : (k < 62 ? 'a' + k - 36 : '#')));
        }
        putchar('\n');
    }
    return 0;
}
