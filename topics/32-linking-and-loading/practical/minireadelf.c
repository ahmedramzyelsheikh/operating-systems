/* minireadelf — `readelf -h -l -S -d` in miniature: header, segments, sections, needed libraries */
#include "elf.h"

static const char *ptype(Elf64_Word t)
{
    switch (t) {
    case PT_LOAD: return "LOAD"; case PT_DYNAMIC: return "DYNAMIC"; case PT_INTERP: return "INTERP";
    case PT_NOTE: return "NOTE"; case PT_PHDR: return "PHDR"; case PT_TLS: return "TLS";
    case PT_GNU_STACK: return "GNU_STACK"; case PT_GNU_RELRO: return "GNU_RELRO"; case PT_GNU_EH_FRAME: return "GNU_EH_FRAME";
    default: return "other";
    }
}

int main(int argc, char **argv)
{
    struct elf_file f;
    const char *path = argc > 1 ? argv[1] : "/proc/self/exe";
    if (elf_open(path, &f)) { fprintf(stderr, "%s: not a 64-bit ELF file\n", path); return 1; }
    printf("%s: %s, machine %d, entry 0x%lx\n", path,
           f.eh->e_type == ET_EXEC ? "EXEC (fixed address)" : f.eh->e_type == ET_DYN ? "DYN (PIE or shared object)" : "other",
           f.eh->e_machine, (unsigned long)f.eh->e_entry);
    const char *interp = elf_interp(&f);
    printf("interpreter: %s\n", interp ? interp : "(none: statically linked)");
    puts("segments (what the kernel/loader maps):");
    for (int i = 0; i < f.eh->e_phnum; i++) {
        const Elf64_Phdr *p = elf_phdr(&f, i);
        printf("  %-13s vaddr 0x%08lx filesz %7lu memsz %7lu %c%c%c\n", ptype(p->p_type), (unsigned long)p->p_vaddr,
               (unsigned long)p->p_filesz, (unsigned long)p->p_memsz, p->p_flags & PF_R ? 'r' : '-', p->p_flags & PF_W ? 'w' : '-', p->p_flags & PF_X ? 'x' : '-');
    }
    printf("sections (what the linker works with): %d, e.g.", f.eh->e_shnum);
    const char *interesting[] = { ".text", ".rodata", ".data", ".bss", ".plt", ".got", ".dynsym", ".symtab" };
    for (int i = 0; i < 8; i++) if (elf_find_section(&f, interesting[i])) printf(" %s", interesting[i]);
    putchar('\n');
    const char *needed[16];
    int n = elf_needed(&f, needed, 16);
    for (int i = 0; i < n; i++) printf("NEEDED %s\n", needed[i]);
    return 0;
}
