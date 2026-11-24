#include <stdio.h>

#include "temp.h"
#include "graph.h"
#include "assem.h"
#include "color.h"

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

  col->coloring = Temp_layerMap(Temp_empty(), Temp_name());
  col->spills = NULL;

  return col;
}

struct col_result* col_color(G_graph ig, Temp_map initial, Temp_tempList regs) {

}

