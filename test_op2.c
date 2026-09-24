/* SPDX-License-Identifier: Apache-2.0
 *
 * Smoke test for libj2534_openport2. With no hardware it must fail cleanly at
 * PassThruOpen with ERR_DEVICE_NOT_CONNECTED (not crash); with an OpenPort 2.0
 * attached it prints firmware version and battery voltage, then optionally
 * sniffs CAN if you pass a baud rate.
 *
 *   ./test_op2            # open + version + VBATT
 *   ./test_op2 500000     # + open a raw-CAN channel at 500k, pass-all filter,
 *                         #   read frames for 3 s
 */
#include "j2534.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    uint32_t dev = 0, chan = 0, vbatt = 0, filt = 0;
    char fw[80] = {0}, dll[80] = {0}, api[80] = {0};
    char err[80] = {0};
    int rc;

    rc = PassThruOpen(NULL, &dev);
    if (rc != ERR_NOERROR) {
        PassThruGetLastError(err);
        printf("PassThruOpen failed: rc=%d (%s)\n", rc, err);
        /* No device is a valid, expected outcome - not a test failure. */
        return rc == ERR_DEVICE_NOT_CONNECTED ? 0 : 1;
    }
    printf("opened device %u\n", dev);

    rc = PassThruReadVersion(dev, fw, dll, api);
    assert(rc == ERR_NOERROR);
    printf("firmware=%s dll=%s api=%s\n", fw, dll, api);

    rc = PassThruIoctl(0, READ_VBATT, NULL, &vbatt);
    printf("VBATT ioctl rc=%d -> %u mV\n", rc, vbatt);

    if (argc > 1) {
        uint32_t baud = strtoul(argv[1], NULL, 10);
        rc = PassThruConnect(dev, CAN, 0, baud, &chan);
        printf("connect CAN @%u rc=%d chan=%u\n", baud, rc, chan);
        if (rc == ERR_NOERROR) {
            PASSTHRU_MSG mask, patt;
            uint32_t n;
            int i;
            memset(&mask, 0, sizeof mask);
            memset(&patt, 0, sizeof patt);
            mask.ProtocolID = patt.ProtocolID = CAN;
            mask.DataSize = patt.DataSize = 4;   /* pass-all: mask 0, pattern 0 */
            rc = PassThruStartMsgFilter(chan, PASS_FILTER, &mask, &patt, NULL, &filt);
            printf("filter rc=%d id=%u\n", rc, filt);

            for (i = 0; i < 30; i++) {
                PASSTHRU_MSG rx[8];
                n = 8;
                rc = PassThruReadMsgs(chan, rx, &n, 100);
                if (rc == ERR_NOERROR) {
                    uint32_t m, b;
                    for (m = 0; m < n; m++) {
                        printf("  RX ts=%u id=%02X%02X%02X%02X data:",
                               rx[m].Timestamp, rx[m].Data[0], rx[m].Data[1],
                               rx[m].Data[2], rx[m].Data[3]);
                        for (b = 4; b < rx[m].DataSize; b++)
                            printf(" %02X", rx[m].Data[b]);
                        printf("\n");
                    }
                }
            }
            PassThruDisconnect(chan);
        }
    }

    PassThruClose(dev);
    printf("closed\n");
    return 0;
}
