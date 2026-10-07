/* session-inspect: report what a Telethon .session file contains, without
 * connecting to anything and without printing the key itself. */
#include <stdio.h>
#include <string.h>

#include "session.h"

static void usage(void) {
