#pragma once
#include <stddef.h>
typedef struct { int s; size_t n; unsigned *p; } mbedtls_mpi;
void mbedtls_mpi_init(mbedtls_mpi *); void mbedtls_mpi_free(mbedtls_mpi *);
int mbedtls_mpi_read_binary(mbedtls_mpi *, const unsigned char *, size_t); int mbedtls_mpi_write_binary(const mbedtls_mpi *, unsigned char *, size_t);
int mbedtls_mpi_exp_mod(mbedtls_mpi *, const mbedtls_mpi *, const mbedtls_mpi *, const mbedtls_mpi *, mbedtls_mpi *);
