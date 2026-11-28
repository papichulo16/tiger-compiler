#include <stdio.h>

#include "util.h"
#include "symbol.h"
#include "temp.h"
#include "tree.h"
#include "absyn.h"
#include "assem.h"
#include "frame.h"
#include "graph.h"
#include "errormsg.h"
#include "table.h"
#include "graph.h"
#include "flowgraph.h"
#include "liveness_set.h"

typedef struct fg_node fg_node_t;

struct fg_node {

  Temp_label label;

  AS_instrList start;
  AS_instrList end; 

  Temp_tempList def;
  Temp_tempList use;
  Temp_tempList in;
  Temp_tempList out;
};

int node_list_sz(G_nodeList nl) {

  int c = 0;

  for (;nl; nl = nl->tail)
    c += 1;

  return c;
}

int instr_list_sz_to(AS_instrList nl, AS_instrList end) {

  int c = 0;

  for (;nl && nl != end; nl = nl->tail)
    c += 1;

  return c;
}

static G_node fg_find_node(G_graph g, Temp_label l) {

  G_nodeList nl = G_nodes(g);
  fg_node_t* info;

  for (;nl; nl = nl->tail) {

    info = G_nodeInfo(nl->head);

    if (info->label == l)
      return nl->head;
  }

  return NULL;
}

static bool fg_temp_in_list(Temp_temp t, Temp_tempList tl) {

  bool found = false;

  for (; tl && !found; tl = tl->tail)
    found = tl->head == t;

  return found;
}

static Temp_tempList fg_add_temp(Temp_temp t, Temp_tempList tl) {

  if (!fg_temp_in_list(t, tl))
    tl = Temp_TempList(t, tl);

  return tl;
}

static Temp_tempList fg_add_temp_list(Temp_tempList t, Temp_tempList tl) {

  if (t)
    return fg_add_temp(t->head, fg_add_temp_list(t->tail, tl));

  return tl;
}

static Temp_tempList fg_init_def(G_graph g, AS_instrList s, AS_instrList e) {

  if (s && s->head && (s->head->kind == I_MOVE || s->head->kind == I_OPER) &&
      s->head->u.MOVE.dst) {

    if (s == e)
      return fg_add_temp_list(s->head->u.MOVE.dst, NULL);

    return fg_add_temp_list(s->head->u.MOVE.dst,
        fg_init_def(g, s->tail, e));
  }

  if (s && s != e)
    return fg_init_def(g, s->tail, e);

  return NULL;
}

static Temp_tempList fg_init_use(G_graph g, AS_instrList s, AS_instrList e) {

  Temp_tempList rest;
  Temp_tempList live;

  if (s && s->head && (s->head->kind == I_MOVE || s->head->kind == I_OPER)) {

    rest = s == e ? NULL : fg_init_use(g, s->tail, e);

    live = live_set_sub(rest, s->head->u.MOVE.dst);
    live_set_free(rest);

    return fg_add_temp_list(s->head->u.MOVE.src, live);
  }

  if (s && s != e)
    return fg_init_use(g, s->tail, e);

  return NULL;
}

static void fg_add_node(G_graph g, AS_instrList s, AS_instrList e) {

  fg_node_t* node = malloc(sizeof(fg_node_t));

  node->label = s->head->u.LABEL.label;
  node->start = s;
  node->end = e;
  node->def = fg_init_def(g, s, e);
  node->use = fg_init_use(g, s, e);
  node->in = NULL;
  node->out = NULL;

  G_Node(g, node);
}

static void fg_add_instr_list(G_graph g, AS_instrList il) {

  AS_instrList start = NULL;
  AS_instrList prev = NULL;

  for (AS_instrList cur = il; cur; cur = cur->tail) {

    if (cur->head->kind == I_LABEL) {

      if (start) {

        fg_add_node(g, start, prev);
        start = cur;
        prev = NULL;

      } else start = cur;
    }

    else if (cur->head->kind == I_OPER && cur->head->u.OPER.jumps) {

        fg_add_node(g, start, cur);
        start = NULL;
    }

    prev = cur;
  }

  if (start)
    fg_add_node(g, start, prev);
}

static void fg_node_attach_endpoints(G_graph g, G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  AS_instr end;
  G_node to;

  if (!info->end || !info->end->head)
    return;

  end = info->end->head;

  if ((end->kind != I_OPER || !end->u.OPER.jumps)) {

    if (info->end->tail && 
        (to = fg_find_node(g, info->end->tail->head->u.LABEL.label),
        to)) 
      G_addEdge(n, to);

    return;
  }

  for (Temp_labelList l = info->end->head->u.OPER.jumps->labels;
      l; l = l->tail) {

    if (to = fg_find_node(g, l->head), to)
      G_addEdge(n, to);
  }
}

static void fg_attach_endpoints(G_graph g) {

  G_nodeList nl = G_nodes(g);

  for(;nl; nl = nl->tail) {

    fg_node_attach_endpoints(g, nl->head);
  } 
}

Temp_tempList fg_in(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  return info->in;
}

Temp_tempList fg_out(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  return info->out;
}

void fg_set_in(G_node n, Temp_tempList in) {

  fg_node_t* info = G_nodeInfo(n);
  info->in = in;
}

void fg_set_out(G_node n, Temp_tempList out) {

  fg_node_t* info = G_nodeInfo(n);
  info->out = out;
}

Temp_tempList fg_def(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  return info->def;
}

Temp_tempList fg_use(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  return info->use;
}

AS_instrList fg_get_start_instr(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  return info->start;
}

AS_instrList fg_get_end_instr(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  return info->end;
}

static Temp_tempList fg_copy_temps(Temp_tempList tl) {

  Temp_tempList copy = NULL;

  for (; tl; tl = tl->tail)
    copy = fg_add_temp(tl->head, copy);

  return copy;
}

static void fg_init_instr_temps(fg_node_t* node, AS_instr i) {

  node->def = NULL;
  node->use = NULL;

  switch (i->kind) {

  case I_OPER:

    node->def = fg_copy_temps(i->u.OPER.dst);
    node->use = fg_copy_temps(i->u.OPER.src);
    break;

  case I_MOVE:

    node->def = fg_copy_temps(i->u.MOVE.dst);
    node->use = fg_copy_temps(i->u.MOVE.src);
    break;

  case I_LABEL:

    break;
  }
}

static G_node fg_add_instr_node(G_graph g, AS_instrList cur) {

  fg_node_t* node = malloc(sizeof(fg_node_t));

  node->label = cur->head->kind == I_LABEL ? cur->head->u.LABEL.label : NULL;
  node->start = cur;
  node->end = cur;
  node->in = NULL;
  node->out = NULL;
  fg_init_instr_temps(node, cur->head);

  return G_Node(g, node);
}

static bool fg_instr_is_jump(AS_instr i) {

  return i->kind == I_OPER && i->u.OPER.jumps;
}

static void fg_add_instrs(G_graph g, AS_instrList il) {

  G_node prev = NULL;
  G_node n;

  for (AS_instrList cur = il; cur; cur = cur->tail) {

    n = fg_add_instr_node(g, cur);

    if (prev && !fg_instr_is_jump(fg_get_start_instr(prev)->head))
      G_addEdge(prev, n);

    prev = n;
  }
}

static void fg_node_attach_jumps(G_graph g, G_node n) {

  AS_instr i = fg_get_start_instr(n)->head;
  G_node to;

  if (!fg_instr_is_jump(i))
    return;

  for (Temp_labelList l = i->u.OPER.jumps->labels; l; l = l->tail) {

    if (to = fg_find_node(g, l->head), to)
      G_addEdge(n, to);
  }
}

static void fg_attach_jumps(G_graph g) {

  for (G_nodeList nl = G_nodes(g); nl; nl = nl->tail)
    fg_node_attach_jumps(g, nl->head);
}

AS_instrList fg_copy_node_instrs(G_node n) {

  fg_node_t* info = G_nodeInfo(n);
  AS_instrList head = NULL;
  AS_instrList tail = NULL;
  AS_instrList cell;
  bool done = false;

  for (AS_instrList cur = info->start; cur && !done; cur = cur->tail) {

    cell = AS_InstrList(cur->head, NULL);

    if (tail)
      tail = tail->tail = cell;
    else
      head = tail = cell;

    done = cur == info->end;
  }

  return head;
}

static void fg_free_temp_list(Temp_tempList tl) {

  Temp_tempList next;

  for (; tl; tl = next) {

    next = tl->tail;
    free(tl);
  }
}

static void fg_free_node(fg_node_t* node) {

  fg_free_temp_list(node->def);
  fg_free_temp_list(node->use);
  free(node);
}

void fg_free(G_graph fg) {

  for (G_nodeList nl = G_nodes(fg); nl; nl = nl->tail)
    fg_free_node(G_nodeInfo(nl->head));

  G_free(fg);
}

G_graph fg_assem_flowgraph(AS_instrList il) {

  G_graph graph = G_Graph();

  fg_add_instr_list(graph, il);
  fg_attach_endpoints(graph);

  return graph;
}

G_graph fg_assem_instr_flowgraph(AS_instrList il) {

  G_graph graph = G_Graph();

  fg_add_instrs(graph, il);
  fg_attach_jumps(graph);

  return graph;
}

static void show_info(void* info) {

  fg_node_t* node = (fg_node_t *) info;
  char* label;

  if (!node->start || !node->start->head) {

    printf("node start not exist??\n");
    return;
  }

  if (node->start->head->kind != I_LABEL) {

    printf("instr=\"%s\"\n", node->start->head->u.OPER.assem);
    return;
  }

  label = Temp_labelstring(node->label);
  printf("%s, end=\"%s\", sz=%d\n", label, node->end ? node->end->head->u.OPER.assem : "NULL", instr_list_sz_to(node->start, node->end));

  printf(" [def]: ");
  print_temp_list(node->def);
  printf(" [use]: ");
  print_temp_list(node->use);
  printf(" [in]: ");
  print_temp_list(node->in);
  printf(" [out]: ");
  print_temp_list(node->out);
}

void fg_print(G_graph fg) {

  printf("\n===== fg print: ===== \n");
  G_show(stdout, G_nodes(fg), show_info);
}

