#include "check.h"

#include "runtime/debug_log.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The log's two promises: nothing when off, and one line per event that is on
   disk before the next thing happens. */

static void test_off_until_opened(void) {
    check_int("off", debug_log_active(), 0);
    debug_log_write("tune", "%d", 1);
    check_int("an empty name opens nothing", debug_log_open(""), -1);
    check_int("nor does none", debug_log_open(NULL), -1);
    check_int("and it is still off", debug_log_active(), 0);
}

static void test_one_line_per_event(void) {
    char path[] = "/tmp/sdrprobe_debug_log_XXXXXX";
    char line[128] = "", keyword[32] = "", what[32] = "";
    double at = -1.0;
    int value = 0;
    FILE *in;
    int fd = mkstemp(path);

    check_true("a file to write to", fd >= 0);
    if (fd < 0)
        return;
    close(fd);
    check_int("opens", debug_log_open(path), 0);
    check_int("and is on", debug_log_active(), 1);
    debug_log_write("tune", "%s %d", "hz", 948400000);

    /* Read before the log is closed: it is most wanted when the program is
       about to stop. */
    in = fopen(path, "r");
    check_true("readable while open", in != NULL);
    if (in) {
        check_true("a line is there", fgets(line, sizeof(line), in) != NULL);
        check_int("a time, a keyword and what was said",
                  sscanf(line, "%lf %31s %31s %d", &at, keyword, what,
                         &value), 4);
        check_true("the time counts from opening", at >= 0.0 && at < 5.0);
        check_str("the keyword", keyword, "tune");
        check_str("the text", what, "hz");
        check_int("and its number", value, 948400000);
        check_true("ending the line", line[strlen(line) - 1] == '\n');
        fclose(in);
    }
    debug_log_close();
    check_int("closed is off", debug_log_active(), 0);
    unlink(path);
}

int main(void) {
    test_off_until_opened();
    test_one_line_per_event();
    return check_report("the debug log: off by default, one flushed line per event");
}
