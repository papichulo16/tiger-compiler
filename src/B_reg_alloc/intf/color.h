/*
 * color.h - Data structures and function prototypes for coloring algorithm
 *             to determine register allocation.
 */

struct col_result {Temp_map coloring; Temp_tempList spills;};
struct col_result* col_color(G_graph ig, Temp_map initial, Temp_tempList regs);

