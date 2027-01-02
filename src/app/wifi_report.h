#ifndef WIFI_REPORT_H
#define WIFI_REPORT_H

struct app;

/*
 * `--wifi-scan`, and `--technology wifi --decode`: what was heard, once it is
 * over. Both take the worker running and return what the run exits with.
 *
 * No network name and no address is printed unless `--wifi-names` asks
 * (docs/adr/0033-*).
 */
int wifi_scan_report(struct app *app);
int wifi_decode_report(struct app *app);

#endif
