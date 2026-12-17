/*
 * ir_profile.h — `.ir` profile names and rules (TASKS.md AKN-0015). Pure;
 * host-tested.
 *
 * A profile is a file in captures/ whose name is `<base>.ir`. The base is
 * what the operator types: 1..29 characters of [A-Za-z0-9._-], not starting
 * with '.', so the full name is at most the 32-character storage limit and
 * can never leave captures/ (akn_storage name rules). Names are compared
 * case-insensitively for conflicts because the FAT volume is.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "akn_err.h"

#define IR_PROFILE_NAME_MAX 32 /* full file name including ".ir" */
#define IR_PROFILE_BASE_MAX (IR_PROFILE_NAME_MAX - 3)

/*
 * Checks a base name. On failure returns false and, when why != NULL, sets
 * *why to a short static reason: "empty", "too long", "starts with ." or
 * "bad char".
 */
bool ir_profile_base_valid(const char *base, const char **why);

/* Builds "<base>.ir" into out. AKN_ERR_INVALID_ARG (and *why) for a bad
 * base or a buffer too small; AKN_OK otherwise. */
akn_err_t ir_profile_build(const char *base, char *out, size_t len, const char **why);

/* True when name is a valid full profile name ("<valid base>.ir"). */
bool ir_profile_name_valid(const char *name);

/* Copies the base part of a valid profile name (without ".ir") into out.
 * False for an invalid name or a buffer too small. */
bool ir_profile_base_of(const char *name, char *out, size_t len);

/* Case-insensitive equality (ASCII), for conflict checks. */
bool ir_profile_same_name(const char *a, const char *b);
