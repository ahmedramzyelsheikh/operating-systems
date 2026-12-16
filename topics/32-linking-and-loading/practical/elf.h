/* elf.h — just enough ELF64 parsing to answer "what is this binary?" (uses the system's <elf.h> definitions) */
#ifndef LAB_ELF_H
#define LAB_ELF_H

#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct elf_file { const unsigned char *base; size_t size; const Elf64_Ehdr *eh; };

static inline int elf_open(const char *path, struct elf_file *f)
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return -1;
    f->base = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (f->base == MAP_FAILED) return -1;
    f->size = (size_t)st.st_size;
    f->eh = (const Elf64_Ehdr *)f->base;
    return memcmp(f->eh->e_ident, ELFMAG, SELFMAG) == 0 && f->eh->e_ident[EI_CLASS] == ELFCLASS64 ? 0 : -1;
}

static inline const Elf64_Phdr *elf_phdr(const struct elf_file *f, int i) { return (const Elf64_Phdr *)(f->base + f->eh->e_phoff) + i; }
static inline const Elf64_Shdr *elf_shdr(const struct elf_file *f, int i) { return (const Elf64_Shdr *)(f->base + f->eh->e_shoff) + i; }
static inline const char *elf_section_name(const struct elf_file *f, int i)
{
    const Elf64_Shdr *strtab = elf_shdr(f, f->eh->e_shstrndx);
    return (const char *)f->base + strtab->sh_offset + elf_shdr(f, i)->sh_name;
}
static inline const Elf64_Shdr *elf_find_section(const struct elf_file *f, const char *name)
{
    for (int i = 0; i < f->eh->e_shnum; i++) if (strcmp(elf_section_name(f, i), name) == 0) return elf_shdr(f, i);
    return NULL;
}
/* PT_INTERP: the dynamic loader the kernel must run first (absent in static binaries) */
static inline const char *elf_interp(const struct elf_file *f)
{
    for (int i = 0; i < f->eh->e_phnum; i++) if (elf_phdr(f, i)->p_type == PT_INTERP) return (const char *)f->base + elf_phdr(f, i)->p_offset;
    return NULL;
}
/* count DT_NEEDED entries: the shared libraries this object asks the loader for */
static inline int elf_needed(const struct elf_file *f, const char **names, int max)
{
    const Elf64_Shdr *dyn = elf_find_section(f, ".dynamic"), *dynstr = elf_find_section(f, ".dynstr");
    if (!dyn || !dynstr) return 0;
    int n = 0;
    for (const Elf64_Dyn *d = (const Elf64_Dyn *)(f->base + dyn->sh_offset); d->d_tag != DT_NULL; d++)
        if (d->d_tag == DT_NEEDED && n < max) names[n++] = (const char *)f->base + dynstr->sh_offset + d->d_un.d_val;
    return n;
}

#endif
