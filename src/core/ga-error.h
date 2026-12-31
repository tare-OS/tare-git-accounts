/* SPDX-License-Identifier: MIT */

#pragma once

#include <glib.h>

#define GA_ERROR (ga_error_quark ())

typedef enum {
	GA_ERROR_FAILED,	/* a program failed: the message is its own last line */
	GA_ERROR_GIT_MISSING,
	GA_ERROR_GH_MISSING,
	GA_ERROR_NO_CODE,	/* gh printed no code in time */
	GA_ERROR_TIMED_OUT,	/* the code expired */
	GA_ERROR_PARSE,		/* gh printed what could not be read */
	GA_ERROR_PROFILES,	/* the profiles file cannot be used */
	GA_ERROR_INVALID	/* a name or email that cannot be written */
} GaError;

GQuark	ga_error_quark	(void);
