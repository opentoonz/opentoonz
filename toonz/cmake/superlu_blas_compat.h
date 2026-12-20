#pragma once

#include "slu_Cnames.h"

/* The four Fortran BLAS routines used by the vendor BLAS branches. */
extern void dgemm_(const char *, const char *, const int *, const int *,
                   const int *, const double *, const double *, const int *,
                   const double *, const int *, const double *, double *,
                   const int *);
extern void dgemv_(const char *, const int *, const int *, const double *,
                   const double *, const int *, const double *, const int *,
                   const double *, double *, const int *);
extern void dtrsm_(const char *, const char *, const char *, const char *,
                   const int *, const int *, const double *, const double *,
                   const int *, double *, const int *);
extern void dtrsv_(const char *, const char *, const char *, const int *,
                   const double *, const int *, double *, const int *);
