/* ringbuf_lab.h — the ioctl interface, shared by the driver and user programs */
#ifndef RINGBUF_LAB_H
#define RINGBUF_LAB_H

#include <linux/ioctl.h>

#define RB_SIZE 4096
#define RB_MAGIC 'r'
#define RB_IOC_COUNT _IOR(RB_MAGIC, 1, int)     /* bytes currently buffered */
#define RB_IOC_CLEAR _IO(RB_MAGIC, 2)           /* discard everything */

#endif
