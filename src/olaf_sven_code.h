// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_sven_code.h
 * @brief Pack and compare the codes of Sven, the Small Vector Encoding Network.
 *
 * A code describes one second of audio with 128 numbers at two bits each. The first
 * half holds the signs and doubles as a sketch for a quick first comparison. Nothing
 * here allocates memory.
 *
 * The comparisons have a portable version in olaf_sven_compare.c and one for Apple
 * silicon in olaf_sven_compare_neon.c. Link exactly one of them.
 */
#ifndef OLAF_SVEN_CODE_H
#define OLAF_SVEN_CODE_H

#include <stddef.h>
#include <stdint.h>

enum {
    OLAF_SVEN_DIMENSIONS = 128, /**< Numbers in a network output vector. */
    OLAF_SVEN_SKETCH_BYTES = OLAF_SVEN_DIMENSIONS / 8, /**< Size of the sign bits. */
    OLAF_SVEN_CODE_BYTES = 2 * OLAF_SVEN_SKETCH_BYTES /**< Size of a stored code. */
};

/** A stored code. Bit d % 8 of byte d / 8 belongs to dimension d. */
typedef struct {
    uint8_t sign[OLAF_SVEN_SKETCH_BYTES]; /**< Set for positive values. */
    uint8_t large[OLAF_SVEN_SKETCH_BYTES]; /**< Set for values far from zero. */
} Olaf_Sven_Code;

/**
 * One query vector prepared for many comparisons, in whole numbers. All versions of
 * the comparison functions therefore return identical results.
 */
typedef struct {
    int8_t value[OLAF_SVEN_DIMENSIONS]; /**< Vector scaled to -127..127. */
    int16_t subset[OLAF_SVEN_DIMENSIONS / 4][16]; /**< Sums of every selection of four values. */
    int32_t total; /**< Sum of all values. */
    float scale; /**< Converts whole numbers back to vector units. */
} Olaf_Sven_Query;

/** Pack a rotated vector of unit length from the network. */
void olaf_sven_code_pack(const float *vector, Olaf_Sven_Code *code);

/** Prepare a rotated vector of unit length for comparisons. */
void olaf_sven_query_init(Olaf_Sven_Query *query, const float *vector);

/** @return Approximate cosine similarity between the query and a stored code. */
float olaf_sven_similarity(const Olaf_Sven_Query *query, const Olaf_Sven_Code *code);

/**
 * Compare the query with the sketches of many records. This is the innermost loop of
 * a search. A sketch similarity is its sum times olaf_sven_sketch_scale().
 * @param records First sketch, followed by others every stride bytes.
 * @param stride Distance between sketches, at least OLAF_SVEN_SKETCH_BYTES.
 * @param count Number of records.
 * @param sums Receives one whole number per record, larger for more similar codes.
 */
void olaf_sven_sketch_sums(const Olaf_Sven_Query *query, const uint8_t *records,
                           size_t stride, size_t count, int32_t *sums);

/**
 * Compare the query with cell centers of one byte per dimension.
 * @param centers Vectors of OLAF_SVEN_DIMENSIONS bytes, all with the same scale.
 * @param sums Receives one whole number per center, larger for closer centers.
 */
void olaf_sven_center_sums(const Olaf_Sven_Query *query, const int8_t *centers, size_t count,
                           int32_t *sums);

/** @return Factor from a sketch sum to an approximate cosine similarity. */
float olaf_sven_sketch_scale(const Olaf_Sven_Query *query);

/**
 * Finish a comparison from its three sums. Shared by the versions of
 * olaf_sven_similarity().
 * @param positive Sum of query values where the code is positive.
 * @param large Sum of query values where the code is large.
 * @param both Sum of query values where the code is positive and large.
 * @param count Number of large values in the code.
 */
float olaf_sven_combine(const Olaf_Sven_Query *query, int32_t positive, int32_t large,
                        int32_t both, int count);

#endif
