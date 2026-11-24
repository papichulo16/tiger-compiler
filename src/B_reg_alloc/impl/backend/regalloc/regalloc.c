#include <stdio.h>
#include <string.h>

#include "temp.h"
#include "graph.h"
#include "assem.h"
#include "color.h"
#include "flowgraph.h"
#include "liveness.h"
#include "regalloc.h"

// rax, rbx, r10, r11, r12, r13, r14, r15
#define X86_K_REGS 8

struct reg_list {
  char* reg;
  struct reg_list* next;
};

struct reg_list* g_regs = NULL;

static void* ra_malloc(size_t s) {

  void* p = malloc(s);

  if (!p) {
    printf("bad malloc ra\n");
    exit(-1);
  }

  return p;
}

static struct reg_list* reg_list(char* reg, struct reg_list* next) {

  struct reg_list* p = ra_malloc(sizeof(struct reg_list));

  p->reg = reg;
  p->next = next;

  return p;
}

static void regs_alloc_x86_regs() {

  g_regs = reg_list("rax", reg_list("rbx", reg_list("r10", 
          reg_list("r11", reg_list("r12", reg_list("r13", 
                reg_list("r14", reg_list("r15", NULL))))))));
}

static Temp_tempList regs_x86_regs() {

  static Temp_tempList tl = NULL;

  if (!tl)
    for (int i = 0; i < X86_K_REGS; i++)
      tl = Temp_TempList(Temp_newtemp(), tl);

  return tl;
}

static struct ra_result* ra_init_object(AS_instrList il) {

  struct ra_result* ra = ra_malloc(sizeof(*ra));

  ra->il = il;
  ra->coloring = Temp_layerMap(Temp_empty(), Temp_name());

  return ra;
}

static int alloc_regs(Temp_map color, Temp_tempList temps) {

  char* s;

  if (!g_regs)
    return 0;

  if (!temps)
    return 1;

  s = Temp_look(color, temps->head);

  if (strstr(s, "temp")) {

    Temp_enter(color, temps->head, g_regs->reg);
    g_regs = g_regs->next;
  }

  return alloc_regs(color, temps->tail);
}

static int x86_reg_alloc(AS_instrList il, Temp_map color) {

  AS_instr instr;
  Temp_tempList dst;
  Temp_tempList src;
  
  if (!il)
    return 1;

  instr = il->head;

  if (instr->kind != I_MOVE)
    goto end;

  dst = instr->u.MOVE.dst;
  src = instr->u.MOVE.src;

  if (!alloc_regs(color, dst) || !alloc_regs(color, src))
    return 0;

end:
  return x86_reg_alloc(il->tail, color);
}

struct ra_result* ra_reg_alloc(AS_instrList il) {

  G_graph fun_graph = fg_assem_instr_flowgraph(il);
  struct live_graph* lg = live_liveness(fun_graph);
  struct ra_result* ra;
  struct col_result* col;

  if (!lg)
    return NULL;

  ra = ra_init_object(il);
  col = col_color(lg->graph, ra->coloring, regs_x86_regs());

  regs_alloc_x86_regs();
  x86_reg_alloc(ra->il, ra->coloring);

  return ra;
}

