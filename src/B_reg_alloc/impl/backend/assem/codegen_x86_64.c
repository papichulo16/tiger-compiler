#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"
#include "errormsg.h"
#include "temp.h"
#include "tree.h"
#include "assem.h"
#include "codegen.h"

/* 
 * the book says to have a backtick (`) for temporary registers
 * that chapter 11 will take care of
 * */

// 0x7fffffffffffffff = 9223372036854775807
// that is 19 digits, 18 for safe measures
#define CONST_SZ_MAX_BYTES 18

extern int WORD_SZ;
static Temp_temp munch_exp(T_exp e);
static void munch_stm(T_stm s);
static Temp_temp munch_exp_mem(T_exp e);
static void munch_mov_oper_types(T_exp* dst, T_exp* src, char** fstr);

AS_instrList g_instr_list = NULL;

static Temp_tempList L(Temp_temp h, Temp_tempList t) { return Temp_TempList(h, t); }
static Temp_labelList LL(Temp_label h, Temp_labelList t) { return Temp_LabelList(h, t); }

char* strcat_malloc(char* dst, char* src) {
  char* t = malloc(strlen(dst) + strlen(src) + 1);

  strcpy(t, dst);
  strcat(t, src);

  return t;
}

static void emit(AS_instr instr) {

  g_instr_list = AS_InstrList(instr, g_instr_list);
}

static AS_instrList reverse_instr_list(AS_instrList asl, AS_instrList new) {

  AS_instrList reversed;

  if (!asl)
    return new;

  reversed = reverse_instr_list(asl->tail, AS_InstrList(asl->head, new));
  free(asl);

  return reversed;
}

static struct { char* ir; char* x86; } g_reg_map[] = {
  { "fp", "rbp" },
  { "sp", "rsp" },
  { "r0", "rdi" },
  { "r1", "rsi" },
  { "r2", "rdx" },
  { "r3", "rcx" },
  { "r4", "r8" },
  { "r5", "r9" },
};

static char* reg_lookup(T_exp e) {

  char* reg = NULL;
  int i;

  if (!e || e->kind != T_NAME)
    goto out;

  for (i = 0; i < sizeof(g_reg_map) / sizeof(g_reg_map[0]); i++) {

    if (e->u.NAME == Temp_namedlabel(g_reg_map[i].ir)) {

      reg = g_reg_map[i].x86;
      break;
    }
  }

out:
  return reg;
}

bool g_name_exp = false;

static char* munch_operand(T_exp e, char* placeholder, Temp_tempList *list) {

  char* reg = reg_lookup(e);

  if (!reg && e->kind == T_CONST) {

    reg = malloc(CONST_SZ_MAX_BYTES);
    snprintf(reg, CONST_SZ_MAX_BYTES, "%d", e->u.CONST);
  }

  // need to be careful if it calls already from the exp name
  // the munch_exp(e) will cause infinite recursion
  if (!reg && !g_name_exp) {

    reg = placeholder;
    *list = L(munch_exp(e), NULL);
  }

  return reg;
}

static Temp_temp munch_exp_name(T_exp e) {


  Temp_temp r = Temp_newtemp();
  Temp_tempList l = NULL;
  char* reg;
  char* buf = malloc(CONST_SZ_MAX_BYTES*2);

  g_name_exp = true;
  reg = munch_operand(e, "`s0", &l);
  g_name_exp = false;

  if (reg)
    snprintf(buf, CONST_SZ_MAX_BYTES*2, "mov `d0, %s", reg);
  else
    snprintf(buf, CONST_SZ_MAX_BYTES*2, "mov `d0, %s", Temp_labelstring(e->u.NAME));

  emit(AS_Move(buf, L(r, NULL), l));

  return r;
}

// idiv only divides rdx:rax
static void munch_exp_div(Temp_temp r, Temp_temp divisor) {

  emit(AS_Oper("push rdx", NULL, NULL, NULL));
  emit(AS_Move("mov rax, `s0", NULL, L(r, NULL)));
  emit(AS_Oper("cqo", NULL, NULL, NULL));
  emit(AS_Oper("idiv `s0", NULL, L(divisor, NULL), NULL));
  emit(AS_Oper("pop rdx", NULL, NULL, NULL));
  emit(AS_Move("mov `d0, rax", L(r, NULL), NULL));
}

// idiv has no immediate form, so a constant divisor needs its own temp
static Temp_temp munch_div_divisor(char* src, Temp_tempList list) {

  Temp_temp divisor;
  char* buf;

  if (list) {

    divisor = list->head;
    goto out;
  }

  divisor = Temp_newtemp();
  buf = malloc(CONST_SZ_MAX_BYTES + 16);
  snprintf(buf, CONST_SZ_MAX_BYTES + 16, "mov `d0, %s", src);
  emit(AS_Move(buf, L(divisor, NULL), NULL));

out:
  return divisor;
}

static char* label_instr(Temp_label l) {

  size_t sz = strlen(Temp_labelstring(l)) + 2;
  char* instr = malloc(sz);

  snprintf(instr, sz, "%s:", Temp_labelstring(l));

  return instr;
}

static char* cond_jump_mnemonic(T_op op) {

  char* mnemonic = NULL;

  switch (op) {

    case T_eq:

      mnemonic = "je ";
      break;

    case T_ne:

      mnemonic = "jne ";
      break;

    case T_lt:

      mnemonic = "jl ";
      break;

    case T_gt:

      mnemonic = "jg ";
      break;

    case T_le:

      mnemonic = "jle ";
      break;

    case T_ge:

      mnemonic = "jge ";
      break;

    case T_ult:

      mnemonic = "jb ";
      break;

    case T_ule:

      mnemonic = "jbe ";
      break;

    case T_ugt:

      mnemonic = "ja ";
      break;

    case T_uge:

      mnemonic = "jae ";
      break;

    default:
      break;
  }

  return mnemonic;
}

static void munch_cond_jump(char* mnemonic, Temp_label to) {

  Temp_label next = Temp_newlabel();

  emit(AS_Oper(strcat_malloc(mnemonic, Temp_labelstring(to)), NULL, NULL, AS_Targets(LL(to, LL(next, NULL)))));
  emit(AS_Label(label_instr(next), next));
}

static void munch_cond(T_exp e, Temp_label to, bool sense);

static void munch_cond_rel(T_exp e, Temp_label to, bool sense) {

  T_op op = sense ? e->u.OP.op : T_notRel(e->u.OP.op);
  Temp_temp left = munch_exp(e->u.OP.left);
  Temp_temp right = munch_exp(e->u.OP.right);

  emit(AS_Move("cmp `s0, `s1", NULL, L(left, L(right, NULL))));
  munch_cond_jump(cond_jump_mnemonic(op), to);
}

static void munch_cond_and_or(T_exp e, Temp_label to, bool sense) {

  bool is_and = e->u.OP.op == T_and;
  Temp_label skip;

  if (is_and != sense) {

    munch_cond(e->u.OP.left, to, sense);
    munch_cond(e->u.OP.right, to, sense);
    goto out;
  }

  skip = Temp_newlabel();
  munch_cond(e->u.OP.left, skip, !sense);
  munch_cond(e->u.OP.right, to, sense);
  emit(AS_Label(label_instr(skip), skip));

out:
  return;
}

static void munch_cond_value(T_exp e, Temp_label to, bool sense) {

  emit(AS_Move("cmp `s0, 0", NULL, L(munch_exp(e), NULL)));
  munch_cond_jump(sense ? "jne " : "je ", to);
}

static void munch_cond(T_exp e, Temp_label to, bool sense) {

  bool is_op = e->kind == T_OP;
  T_op op = is_op ? e->u.OP.op : T_plus;

  if (is_op && (op == T_and || op == T_or))
    munch_cond_and_or(e, to, sense);
  else if (is_op && op == T_eq && !e->u.OP.right)
    munch_cond(e->u.OP.left, to, !sense);
  else if (is_op && op >= T_eq)
    munch_cond_rel(e, to, sense);
  else
    munch_cond_value(e, to, sense);
}

static Temp_temp munch_exp_bool_value(T_exp e) {

  Temp_temp r = Temp_newtemp();
  Temp_label tr = Temp_newlabel();

  emit(AS_Move("mov `d0, 1", L(r, NULL), NULL));
  munch_cond(e, tr, true);
  emit(AS_Move("mov `d0, 0", L(r, NULL), NULL));
  emit(AS_Label(label_instr(tr), tr));

  return r;
}

static Temp_temp munch_exp_op_left(T_exp left) {

  Temp_temp r = munch_exp(left);
  Temp_temp copy;

  if (left->kind != T_TEMP)
    goto out;

  copy = Temp_newtemp();
  emit(AS_Move("mov `d0, `s0", L(copy, NULL), L(r, NULL)));
  r = copy;

out:
  return r;
}

static Temp_temp munch_exp_op(T_exp e) {

  Temp_temp r;
  Temp_tempList list = NULL;
  T_exp left = e->u.OP.left;
  T_exp right = e->u.OP.right;
  T_op op = e->u.OP.op;
  char* src;
  char* oper;
  char* mnemonic = NULL;
  size_t oper_sz;

  if (op == T_and || op == T_or || op >= T_eq)
    return munch_exp_bool_value(e);

  //emit(AS_Move("mov `d0, `s0", L(r, NULL), L(munch_exp(left), NULL)));
  r = munch_exp_op_left(left);
  src = munch_operand(right, "`s1", &list);

  switch (op) {

    case T_plus:
      mnemonic = "add";
      break;

    case T_minus:
      mnemonic = "sub";
      break;

    case T_mul:
      mnemonic = "imul";
      break;

    case T_div:
      munch_exp_div(r, munch_div_divisor(src, list));
      goto out;

    case T_lshift:
      mnemonic = "shl";
      break;

    case T_rshift:
      mnemonic = "shr";
      break;

    case T_xor:
      mnemonic = "xor";
      break;
  }

  oper_sz = CONST_SZ_MAX_BYTES + 16;
  oper = malloc(oper_sz);
  snprintf(oper, oper_sz, "%s `d0, %s", mnemonic, src);

  emit(AS_Move(oper, L(r, NULL), L(r,list)));

out:
  if (right->kind == T_CONST)
    free(src);

  return r;
}

static void munch_call_params(T_stmList args) {

  if (!args)
    return;

  munch_call_params(args->tail);
  munch_stm(args->head);
}

static char* g_call_saved_regs[] = { "rbx", "r10", "r11", "r12", "r13", "r14", "r15" };

#define CALL_SAVED_REGS_COUNT (sizeof(g_call_saved_regs) / sizeof(*g_call_saved_regs))

static void munch_call_save_regs(void) {

  for (size_t i = 0; i < CALL_SAVED_REGS_COUNT; i++)
    emit(AS_Oper(strcat_malloc("push ", g_call_saved_regs[i]), NULL, NULL, NULL));

  emit(AS_Oper("mov rax, rsp", NULL, NULL, NULL));
  emit(AS_Oper("and rsp, -16", NULL, NULL, NULL));
  emit(AS_Oper("push rax", NULL, NULL, NULL));
  emit(AS_Oper("push rax", NULL, NULL, NULL));
}

static void munch_call_restore_regs(void) {

  emit(AS_Oper("mov rsp, qword [rsp]", NULL, NULL, NULL));

  for (size_t i = CALL_SAVED_REGS_COUNT; i > 0; i--)
    emit(AS_Oper(strcat_malloc("pop ", g_call_saved_regs[i - 1]), NULL, NULL, NULL));
}

static Temp_temp munch_exp_call(T_exp e) {

  T_exp fun = e->u.CALL.fun;
  T_stmList args = e->u.CALL.args;
  Temp_temp r = Temp_newtemp(); 
  char* buf;
  size_t buf_sz;

  // fun should never not be a name label hopefully
  if (fun->kind != T_NAME) {

    fprintf(stderr, "fun not a name??? why??\n");
    exit(-1);
  }

  buf_sz = strlen(Temp_labelstring(fun->u.NAME)) + 8;
  buf = malloc(buf_sz);
  snprintf(buf, buf_sz, "call %s", Temp_labelstring(fun->u.NAME));

  munch_call_params(args);
  munch_call_save_regs();
  emit(AS_Oper(buf, NULL, NULL, NULL));
  munch_call_restore_regs();
  emit(AS_Move("mov `d0, rax", L(r, NULL), NULL));

  return r;
}

// OP(PLUS|MINUS|MUL, reg, exp) -> [reg op exp]
static char* deref_offsets(T_exp* addr) {

  T_exp op = *addr;
  char* reg = reg_lookup(op->u.OP.left);
  char* deref;
  size_t deref_sz;
  char sign;
  bool using_tmp = false;

  switch (op->u.OP.op) {

    case T_plus:

      sign = '+';
      break;

    case T_minus:

      sign = '-';
      break;

    case T_mul:

      sign = '*';
      break;

    default:

      reg = NULL;
      break;
  }

  if (!reg && op->u.OP.right->kind == T_CONST) {

    reg = malloc(CONST_SZ_MAX_BYTES);
    snprintf(reg, CONST_SZ_MAX_BYTES, "%d", op->u.OP.right->u.CONST);
    using_tmp = true;

  }  else if (!reg) {

    deref = strdup("%s");
    goto out;
  }

  deref_sz = strlen(reg) + 6;
  deref = malloc(deref_sz);

  if (using_tmp) {

    snprintf(deref, deref_sz, "%%s %c %s", sign, reg);
    *addr = op->u.OP.left;
    free(reg);
  }
  else {

    snprintf(deref, deref_sz, "%s %c %%s", reg, sign);
    *addr = op->u.OP.right;
  }

out:
  return deref;
}

static char* deref_fstr(char* fstr, T_exp* addr, bool is_dst) {

  char* deref = deref_offsets(addr);
  size_t tmp_sz = strlen(fstr) + strlen(deref) + 1;
  char* tmp = malloc(tmp_sz);

  if (is_dst)
    snprintf(tmp, tmp_sz, fstr, deref, "%s");
  else
    snprintf(tmp, tmp_sz, fstr, "%s", deref);

  free(deref);

  return tmp;
}

static Temp_temp munch_exp_mem(T_exp e) {

  Temp_temp r = Temp_newtemp(); 
  T_exp dst = NULL;
  T_exp src = e;
  char* fstr = "mov %s, %s";
  char* src_reg;
  char* instr;
  Temp_tempList src_list = NULL;

  munch_mov_oper_types(&dst, &src, &fstr);

  src_reg = munch_operand(src, "`s0", &src_list);

  instr = malloc(strlen(fstr) + strlen("`d0") + strlen(src_reg) + 1);
  sprintf(instr, fstr, "`d0", src_reg);

  emit(AS_Move(instr, L(r, NULL), src_list));

  return r;
}

static Temp_temp munch_exp(T_exp e) {

  Temp_temp r = Temp_newtemp(); 
  char* tmp;

  if (!e)
    goto out;

  switch (e->kind) {

    case T_OP:
      r = munch_exp_op(e);
      break;

    case T_MEM:
      r = munch_exp_mem(e);
      break;

    case T_TEMP:
      return e->u.TEMP;

    case T_ESEQ:
      printf("does this also exist?\n");
      break;

    case T_NAME:
      r = munch_exp_name(e);
      break;

    case T_CONST:

      tmp = malloc(CONST_SZ_MAX_BYTES*2);
      snprintf(tmp, CONST_SZ_MAX_BYTES*2, "mov `d0, %d", e->u.CONST);
      emit(AS_Move(tmp, L(r, NULL), NULL));
      break;

    case T_CALL:
      r = munch_exp_call(e);
      break;
  }

out:
  return r;
}

static void munch_mov_oper_types(T_exp* dst, T_exp* src, char** fstr) {

  if ((*dst) && (*dst)->kind == T_MEM) {

    *fstr = "mov qword [%s], %s";
    *dst = (*dst)->u.MEM;

    if ((*dst)->kind == T_OP)
      *fstr = deref_fstr(*fstr, dst, true);
  }
  else if (*src && (*src)->kind == T_MEM) {

    *fstr = "mov %s, qword [%s]";
    *src = (*src)->u.MEM;

    if ((*src)->kind == T_OP)
      *fstr = deref_fstr(*fstr, src, false);
  }

  // math with a dst same as oper
  // MOVE(NAME X, OP(OP, NAME X, exp))
  else if (*src && *dst && (*dst)->kind == T_NAME && (*src)->kind == T_OP &&
      (*src)->u.OP.left->kind == T_NAME && (*src)->u.OP.left->u.NAME == (*dst)->u.NAME) {

    switch ((*src)->u.OP.op) {

      case T_plus:

        *fstr = "add %s, %s";
        *src = (*src)->u.OP.right;
        break;

      case T_minus:

        *fstr = "sub %s, %s";
        *src = (*src)->u.OP.right;
        break;

      case T_mul:

        *fstr = "imul %s, %s";
        *src = (*src)->u.OP.right;
        break;

      default:
        break;
    }
  }
}

static void munch_stm_move_mem(T_exp dst, T_exp src) {

  char* fstr = "mov %s, %s";
  char* addr_reg;
  char* src_reg;
  char* instr;
  Temp_tempList addr_list = NULL;
  Temp_tempList src_list = NULL;

  munch_mov_oper_types(&dst, &src, &fstr);

  src_reg = munch_operand(src, "`s0", &src_list);
  addr_reg = munch_operand(dst, src_list ? "`s1" : "`s0", &addr_list);

  if (src_list)
    src_list->tail = addr_list;
  else
    src_list = addr_list;

  instr = malloc(strlen(fstr) + strlen(addr_reg) + strlen(src_reg) + 1);
  sprintf(instr, fstr, addr_reg, src_reg);

  emit(AS_Move(instr, NULL, src_list));
}

static void munch_stm_move(T_stm s) {

  T_exp dst = s->u.MOVE.dst;
  T_exp src = s->u.MOVE.src;
  char* fstr = "mov %s, %s";
  char* dst_reg;
  char* src_reg;
  char* instr;
  Temp_tempList dst_list = NULL;
  Temp_tempList src_list = NULL;

  if (dst && dst->kind == T_MEM) {

    munch_stm_move_mem(dst, src);
    goto out;
  }

  munch_mov_oper_types(&dst, &src, &fstr);

  dst_reg = munch_operand(dst, "`d0", &dst_list);
  src_reg = munch_operand(src, "`s0", &src_list);

  instr = malloc(strlen(fstr) + strlen(dst_reg) + strlen(src_reg) + 1);
  sprintf(instr, fstr, dst_reg, src_reg);

  emit(AS_Move(instr, dst_list, src_list));

out:
  return;
}

static void munch_stm_cjump(T_stm s) {

  munch_cond(s->u.CJUMP.cond, s->u.CJUMP.tr, true);
}

static void munch_stm(T_stm s) {

  char* tmp;
  size_t tmp_sz;

  if (!s)
    return;

  switch (s->kind) {

    case T_SEQ:
      printf("does this ever hit?\n");
      break;

    case T_LABEL:

      tmp_sz = strlen(Temp_labelstring(s->u.LABEL)) + 2;
      tmp = malloc(tmp_sz);

      snprintf(tmp, tmp_sz, "%s:", Temp_labelstring(s->u.LABEL));
      emit(AS_Label(tmp, s->u.LABEL));
      break;

    case T_JUMP:

      tmp_sz = strlen(Temp_labelstring(s->u.JUMP.exp->u.NAME)) + 8;
      tmp = malloc(tmp_sz);

      snprintf(tmp, tmp_sz, "jmp %s", Temp_labelstring(s->u.JUMP.exp->u.NAME));
      emit(AS_Oper(tmp, NULL, NULL, AS_Targets(s->u.JUMP.jumps)));

      break;

    case T_CJUMP:
      munch_stm_cjump(s);
      break;

    case T_MOVE:
      munch_stm_move(s);
      break;

    case T_EXP:

      // assuming and exp stm is a retval
      emit(AS_Move("mov rax, `s0", NULL, L(munch_exp(s->u.EXP), NULL)));
      break;
  }
}

static bool is_sp(T_exp e) {

  return e && e->kind == T_NAME && e->u.NAME == Temp_namedlabel("sp"); }

// OP(op, NAME sp, CONST WORD_SZ)
static bool is_sp_offset(T_exp e, T_op op) {

  return e && e->kind == T_OP && e->u.OP.op == op && is_sp(e->u.OP.left)
    && e->u.OP.right && e->u.OP.right->kind == T_CONST && e->u.OP.right->u.CONST == WORD_SZ;
}

static bool munch_push_pop(T_stmList stml) {

  T_stm head;
  T_stm tail;
  T_exp head_src;
  T_exp head_dst;
  T_exp tail_src;
  T_exp tail_dst;
  char* reg;
  char* instr;
  Temp_tempList list = NULL;

  if (!stml->tail || !stml->tail->head)
    return false;

  head = stml->head;
  tail = stml->tail->head;

  if (head->kind != T_MOVE || tail->kind != T_MOVE)
    return false;

  head_src = head->u.MOVE.src;
  head_dst = head->u.MOVE.dst;
  tail_src = tail->u.MOVE.src;
  tail_dst = tail->u.MOVE.dst;

  if (!head_src || !head_dst || !tail_src || !tail_dst)
    return false;

  // push 
  // MOVE(NAME sp, OP(MINUS, NAME sp, CONST 8))
  // MOVE(MEM(NAME sp), exp)
  if (is_sp(head_dst) && is_sp_offset(head_src, T_minus)
      && tail_dst->kind == T_MEM && is_sp(tail_dst->u.MEM)) {

    reg = munch_operand(tail_src, "`s0", &list);
    instr = malloc(strlen("push ") + strlen(reg) + 1);
    sprintf(instr, "push %s", reg);

    emit(AS_Oper(instr, NULL, list, NULL));
    return true;
  }

  // pop
  // MOVE(exp, MEM(NAME sp))
  // MOVE(NAME sp, OP(PLUS, NAME sp, CONST 8))
  if (head_src->kind == T_MEM && is_sp(head_src->u.MEM)
      && is_sp(tail_dst) && is_sp_offset(tail_src, T_plus)) {

    reg = munch_operand(head_dst, "`d0", &list);
    instr = malloc(strlen("pop ") + strlen(reg) + 1);
    sprintf(instr, "pop %s", reg);

    emit(AS_Oper(instr, list, NULL, NULL));
    return true;
  }
  
  return false;
}

AS_instrList codegen(T_stmList stml) {

  AS_instrList tmp;

  g_instr_list = NULL;

  for (;stml; stml = stml->tail) {

    if (!stml->head)
      continue;

    if (munch_push_pop(stml))
      stml = stml->tail; // to skip two instructions
    else
      munch_stm(stml->head);
  }

  emit(AS_Oper("ret", NULL, NULL, NULL));

  g_instr_list = reverse_instr_list(g_instr_list, NULL);

  tmp = g_instr_list;
  g_instr_list = NULL;

  return tmp;
}

