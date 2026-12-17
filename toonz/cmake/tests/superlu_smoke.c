// Exercise the SuperLU 4.1 factor/solve path used by tnzext.
#include "slu_ddefs.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>

static int solve_once(void) {
  // A symmetric tridiagonal matrix times [1, 2, 3] gives [6, 10, 8].
  double values[] = {4, 1, 1, 3, 1, 1, 2};
  int rows[] = {0, 1, 0, 1, 2, 1, 2};
  int cols[] = {0, 2, 5, 7};
  double rhs[] = {6, 10, 8};
  int perm_c[3], perm_r[3], etree[3], info;
  SuperMatrix a, ac, b, l = {0}, u = {0};
  superlu_options_t options;
  SuperLUStat_t stat;
  set_default_options(&options);
  options.PrintStat = NO;

  dCreate_CompCol_Matrix(&a, 3, 3, 7, values, rows, cols, SLU_NC, SLU_D,
                         SLU_GE);
  dCreate_Dense_Matrix(&b, 3, 1, rhs, 3, SLU_DN, SLU_D, SLU_GE);
  get_perm_c(3, &a, perm_c);
  sp_preorder(&options, &a, perm_c, etree, &ac);
  StatInit(&stat);
  dgstrf(&options, &ac, sp_ienv(1), sp_ienv(2), etree, NULL, 0, perm_c, perm_r,
         &l, &u, &stat, &info);
  if (info == 0)
    dgstrs(NOTRANS, &l, &u, perm_c, perm_r, &b, &stat, &info);

  int ok = info == 0 && fabs(rhs[0] - 1) < 1e-12 &&
           fabs(rhs[1] - 2) < 1e-12 && fabs(rhs[2] - 3) < 1e-12;
  if (l.Store) Destroy_SuperNode_Matrix(&l);
  if (u.Store) Destroy_CompCol_Matrix(&u);
  Destroy_CompCol_Permuted(&ac);
  Destroy_SuperMatrix_Store(&a);
  Destroy_SuperMatrix_Store(&b);
  StatFree(&stat);
  return ok;
}

static void *worker(void *arg) {
  int *ok = arg;
  *ok = 1;
  for (int i = 0; i < 100; ++i) {
    if (!solve_once()) {
      *ok = 0;
      break;
    }
  }
  return NULL;
}

int main(void) {
  // Warm up the library's existing machine-constant initialization.
  if (!solve_once()) return 1;
  pthread_t threads[4];
  int ok[4] = {0};
  int started = 0;
  for (; started < 4; ++started) {
    if (pthread_create(&threads[started], NULL, worker, &ok[started]) != 0)
      break;
  }
  int passed = started == 4;
  for (int i = 0; i < started; ++i) {
    if (pthread_join(threads[i], NULL) != 0) return 1;
    if (!ok[i]) passed = 0;
  }
  if (!passed) {
    fprintf(stderr, "SuperLU factor/solve smoke test failed\n");
    return 1;
  }
  puts("SuperLU factor/solve smoke test passed (401 solves)");
  return 0;
}
