// SPDX-License-Identifier: GPL-2.0
/*
 * ringbuf_lab — /dev/ringbuf_lab, a character device that behaves like a 4 KiB pipe:
 *   write() appends (partial writes when nearly full, blocks when full unless O_NONBLOCK),
 *   read() consumes (blocks while empty unless O_NONBLOCK → -EAGAIN),
 *   poll()/select()/epoll report readability and writability,
 *   ioctl(RB_IOC_COUNT) and ioctl(RB_IOC_CLEAR).
 * A mutex protects the buffer; two wait queues let readers and writers sleep until the other side makes progress.
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include "ringbuf_lab.h"

static char buf[RB_SIZE];
static size_t head, count;                       /* data occupies [head, head + count) modulo RB_SIZE */
static DEFINE_MUTEX(lock);
static DECLARE_WAIT_QUEUE_HEAD(readers);
static DECLARE_WAIT_QUEUE_HEAD(writers);

static ssize_t rb_read(struct file *f, char __user *ubuf, size_t len, loff_t *off)
{
	size_t n, first;

	if (mutex_lock_interruptible(&lock))
		return -ERESTARTSYS;
	while (count == 0) {                          /* sleep until a writer adds data (re-check after waking) */
		mutex_unlock(&lock);
		if (f->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(readers, READ_ONCE(count) > 0))
			return -ERESTARTSYS;          /* a signal: let the syscall layer restart or return EINTR */
		if (mutex_lock_interruptible(&lock))
			return -ERESTARTSYS;
	}
	n = min(len, count);
	first = min(n, RB_SIZE - head);               /* the data may wrap around the end of the buffer */
	if (copy_to_user(ubuf, buf + head, first) || copy_to_user(ubuf + first, buf, n - first)) {
		mutex_unlock(&lock);
		return -EFAULT;                       /* never trust a user pointer */
	}
	head = (head + n) % RB_SIZE;
	count -= n;
	mutex_unlock(&lock);
	wake_up_interruptible(&writers);              /* space was freed */
	return n;
}

static ssize_t rb_write(struct file *f, const char __user *ubuf, size_t len, loff_t *off)
{
	size_t n, tail, first;

	if (mutex_lock_interruptible(&lock))
		return -ERESTARTSYS;
	while (count == RB_SIZE) {
		mutex_unlock(&lock);
		if (f->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(writers, READ_ONCE(count) < RB_SIZE))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&lock))
			return -ERESTARTSYS;
	}
	n = min(len, RB_SIZE - count);                /* a partial write if there isn't room for all of it */
	tail = (head + count) % RB_SIZE;
	first = min(n, RB_SIZE - tail);
	if (copy_from_user(buf + tail, ubuf, first) || copy_from_user(buf, ubuf + first, n - first)) {
		mutex_unlock(&lock);
		return -EFAULT;
	}
	count += n;
	mutex_unlock(&lock);
	wake_up_interruptible(&readers);              /* data is available */
	return n;
}

static __poll_t rb_poll(struct file *f, poll_table *wait)
{
	__poll_t mask = 0;

	poll_wait(f, &readers, wait);                 /* register on both queues; poll re-calls us on a wake-up */
	poll_wait(f, &writers, wait);
	mutex_lock(&lock);
	if (count > 0)
		mask |= EPOLLIN | EPOLLRDNORM;
	if (count < RB_SIZE)
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&lock);
	return mask;
}

static long rb_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	int n;

	switch (cmd) {
	case RB_IOC_COUNT:
		mutex_lock(&lock);
		n = (int)count;
		mutex_unlock(&lock);
		return put_user(n, (int __user *)arg);
	case RB_IOC_CLEAR:
		mutex_lock(&lock);
		head = count = 0;
		mutex_unlock(&lock);
		wake_up_interruptible(&writers);
		return 0;
	default:
		return -ENOTTY;                       /* the conventional "unknown ioctl" error */
	}
}

static const struct file_operations rb_fops = {
	.owner = THIS_MODULE,
	.read = rb_read,
	.write = rb_write,
	.poll = rb_poll,
	.unlocked_ioctl = rb_ioctl,
	.llseek = noop_llseek,
};

static struct miscdevice rb_dev = {
	.minor = MISC_DYNAMIC_MINOR,                   /* misc devices share major 10 and get a minor automatically */
	.name = "ringbuf_lab",
	.fops = &rb_fops,
	.mode = 0666,                                  /* let unprivileged users try it (a real driver would be stricter) */
};

static int __init rb_init(void)
{
	int ret = misc_register(&rb_dev);              /* creates /dev/ringbuf_lab via devtmpfs/udev */

	if (!ret)
		pr_info("ringbuf_lab: /dev/%s ready (minor %d)\n", rb_dev.name, rb_dev.minor);
	return ret;
}

static void __exit rb_exit(void)
{
	misc_deregister(&rb_dev);
}

module_init(rb_init);
module_exit(rb_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("A blocking ring-buffer character device");
