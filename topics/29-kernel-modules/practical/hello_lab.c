// SPDX-License-Identifier: GPL-2.0
/*
 * hello_lab — a loadable kernel module with the parts every module has:
 *   module parameters (visible in /sys/module/hello_lab/parameters/), init and exit functions, kernel log messages,
 *   and an interface to user space: /proc/hello_lab, generated on each read with the seq_file API.
 *
 *   sudo insmod hello_lab.ko name=student times=2
 *   cat /proc/hello_lab ; sudo dmesg | tail ; sudo rmmod hello_lab
 */
#include <linux/atomic.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>

static char *name = "world";
module_param(name, charp, 0444);
MODULE_PARM_DESC(name, "who to greet");

static int times = 1;
module_param(times, int, 0444);
MODULE_PARM_DESC(times, "how many greetings per read");

static atomic_t reads = ATOMIC_INIT(0);
static struct proc_dir_entry *entry;

static int hello_show(struct seq_file *m, void *v)
{
	int i, n = atomic_inc_return(&reads);

	for (i = 0; i < times; i++)
		seq_printf(m, "hello, %s\n", name);
	seq_printf(m, "reads: %d\n", n);
	seq_printf(m, "jiffies: %lu (HZ=%d), running on CPU %d as pid %d (%s)\n",
		   jiffies, HZ, raw_smp_processor_id(), current->pid, current->comm);
	return 0;
}

static int hello_open(struct inode *inode, struct file *file)
{
	return single_open(file, hello_show, NULL);
}

static const struct proc_ops hello_ops = {
	.proc_open = hello_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static int __init hello_init(void)
{
	if (times < 1 || times > 100)
		return -EINVAL;			/* a failed init refuses the load: insmod reports the error */
	entry = proc_create("hello_lab", 0444, NULL, &hello_ops);
	if (!entry)
		return -ENOMEM;
	pr_info("hello_lab: loaded (name=%s, times=%d)\n", name, times);
	return 0;
}

static void __exit hello_exit(void)
{
	proc_remove(entry);
	pr_info("hello_lab: unloaded after %d reads\n", atomic_read(&reads));
}

module_init(hello_init);
module_exit(hello_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("operating-systems study repository");
MODULE_DESCRIPTION("A loadable module with parameters and a /proc file");
