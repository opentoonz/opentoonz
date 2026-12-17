// Exercise the SuperLU 4.1 factor/solve path used by tnzext.
#include "slu_ddefs.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>

enum { PanelTestOrder = 24 };

static int solve_once(int n) {
  double values[3 * PanelTestOrder - 2], rhs[PanelTestOrder];
  int rows[3 * PanelTestOrder - 2], cols[PanelTestOrder + 1];
  int perm_c[PanelTestOrder], perm_r[PanelTestOrder], etree[PanelTestOrder];
  int nnz = 0, info;
  // A diagonally dominant tridiagonal system with solution x[i] = i + 1.
  // Use an order larger than one panel as well as the original small case.
  for (int i = 0; i < n; ++i) {
    cols[i] = nnz;
    if (i > 0) {
      rows[nnz]     = i - 1;
      values[nnz++] = 1.0;
    }
    rows[nnz]     = i;
    values[nnz++] = 4.0;
    if (i + 1 < n) {
      rows[nnz]     = i + 1;
      values[nnz++] = 1.0;
    }
    rhs[i] = 4.0 * (i + 1) + (i > 0 ? i : 0) + (i + 1 < n ? i + 2 : 0);
  }
  cols[n] = nnz;
  SuperMatrix a, ac, b, l = {0}, u = {0};
  superlu_options_t options;
  SuperLUStat_t stat;
  set_default_options(&options);
  options.PrintStat = NO;

  dCreate_CompCol_Matrix(&a, n, n, nnz, values, rows, cols, SLU_NC, SLU_D,
                         SLU_GE);
  dCreate_Dense_Matrix(&b, n, 1, rhs, n, SLU_DN, SLU_D, SLU_GE);
  get_perm_c(3, &a, perm_c);
  sp_preorder(&options, &a, perm_c, etree, &ac);
  StatInit(&stat);
  dgstrf(&options, &ac, sp_ienv(1), sp_ienv(2), etree, NULL, 0, perm_c, perm_r,
         &l, &u, &stat, &info);
  if (info == 0) dgstrs(NOTRANS, &l, &u, perm_c, perm_r, &b, &stat, &info);

  int ok = info == 0;
  for (int i = 0; ok && i < n; ++i) {
    ok = fabs(rhs[i] - (i + 1)) < 1e-12;
  }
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
  *ok     = 1;
  for (int i = 0; i < 100; ++i) {
    if (!solve_once(i % 2 == 0 ? PanelTestOrder : 3)) {
      *ok = 0;
      break;
    }
  }
  return NULL;
}

int main(void) {
  // Exercise first-use factorization from the concurrent workers.
  pthread_t threads[4];
  int ok[4]   = {0};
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
  if (!passed || !solve_once(3)) {
    fprintf(stderr, "SuperLU factor/solve smoke test failed\n");
    return 1;
  }
  puts("SuperLU factor/solve smoke test passed (401 solves)");
  return 0;
}
