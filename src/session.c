#include "session.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define AUTH_KEY_BYTES 256

/* FNV-1a. Not a cryptographic hash and not meant to be: it exists so two
 * session files carrying the same auth key show the same short string, which
