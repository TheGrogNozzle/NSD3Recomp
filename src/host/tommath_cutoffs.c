// libtommath's multiplication and squaring cutoffs, checked as the program starts.
//
// In Switch builds these four come from the game's own data (tools/extract_data.py; in the
// off-line build, src/desktop/link_data.c). They choose between the Karatsuba, Toom-Cook and
// plain algorithms, and none may be 0: with TOOM_SQR_CUTOFF at 0, mp_sqr and mp_toom_sqr call
// each other until the stack overflows, which closed the game without a word as soon as the
// network's crypto started, on picking Local Communication (issue #32). A value that is not
// positive is set back to libtommath's own default here; the results are the same, as every
// choice computes the same product.
#include <stdio.h>

extern int KARATSUBA_MUL_CUTOFF;
extern int KARATSUBA_SQR_CUTOFF;
extern int TOOM_MUL_CUTOFF;
extern int TOOM_SQR_CUTOFF;

static void Check(int * value, int fallback, const char * name)
{
    if (*value <= 0)
    {
        fprintf(stderr, "crypto: %s was %d in the game's data; using %d\n", name, *value, fallback);
        *value = fallback;
    }
}

__attribute__((constructor)) static void CheckTommathCutoffs(void)
{
    Check(&KARATSUBA_MUL_CUTOFF, 80, "KARATSUBA_MUL_CUTOFF");
    Check(&KARATSUBA_SQR_CUTOFF, 120, "KARATSUBA_SQR_CUTOFF");
    Check(&TOOM_MUL_CUTOFF, 350, "TOOM_MUL_CUTOFF");
    Check(&TOOM_SQR_CUTOFF, 400, "TOOM_SQR_CUTOFF");
}
