#include <stdio.h>
#include <string.h>

#include "temp.h"
#include "graph.h"
#include "assem.h"
#include "color.h"
#include "liveness.h"

static void* col_malloc(size_t s) {

  void* p = malloc(s);

  if (!p) {
    printf("bad malloc col\n");
    exit(-1);
  }

  return p;
}

static struct col_result* col_init_object() {

  struct col_result* col = col_malloc(sizeof(*col));

  col->coloring = Temp_empty();
  col->spills = NULL;

  return col;
}

static int color_is_used(Temp_map col_map, char* col, G_nodeList nodes) {

  Temp_temp t;

  if (!nodes)
    return 0;

  t = live_gtemp(nodes->head);

  if (Temp_look(col_map, t) && !strcmp(Temp_look(col_map, t), col))
    return 1;

  return color_is_used(col_map, col, nodes->tail);
}

static char* find_color(Temp_map col, struct reg_list* regs, G_nodeList edges) {

  for (;regs; regs = regs->next) {
    if (!color_is_used(col, regs->reg, edges))
      break;
  }

  return regs ? regs->reg : NULL;
}

static void color(struct col_result* col, struct reg_list* regs, G_node n) {

  char* color = find_color(col->coloring, regs, G_succ(n));

  if (!color) {

    col->spills = Temp_TempList(live_gtemp(n), col->spills);
    return;
  }

  Temp_enter(col->coloring, live_gtemp(n), color);
}

static void color_nodes(struct col_result* col, struct reg_list* regs, G_nodeList nl) {

  if (!nl)
    return;

  color(col, regs, nl->head);
  color_nodes(col, regs, nl->tail);
}

struct col_result* col_color(G_graph ig, struct reg_list* regs) {

  struct col_result* col = col_init_object();
  G_nodeList nl = G_nodes(ig);

  color_nodes(col, regs, nl);

  return col;
}

