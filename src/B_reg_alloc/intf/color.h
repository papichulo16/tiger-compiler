/*
 * color.h - Data structures and function prototypes for coloring algorithm
 *             to determine register allocation.
 */


struct reg_list {
  char* reg;
  struct reg_list* next;
};

struct col_result {Temp_map coloring; Temp_tempList spills;};
struct col_result* col_color(G_graph ig, struct reg_list* regs);

