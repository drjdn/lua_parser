//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdio.h>
#include <stdlib.h>
#include "pp_sexp.h"

static void print(FILE *fl, lp_node *tree, int *failed);

// Print operators, calls and indexing
static void pp_chain(FILE *fl, lp_node *tree, int *failed) {
  lp_node **chain;
  int n = left_chain(tree, &chain);
  if (chain == NULL) {
    *failed = 1;
    return;
  }
  for (int i = 0; i < n; i++) {
    if (chain[i]->ntype == LP_BOP) {
      fprintf(fl, "(%s ", chain[i]->op);
    } else {
      fprintf(fl, chain[i]->ntype == LP_FC2 ? "(fcall (: " : "(fcall ");
    }
  }
  print(fl, chain[n-1]->vec[0], failed);
  for (int i = n-1; i >= 0; i--) {
    fprintf(fl, " ");
    print(fl, chain[i]->vec[1], failed);
    if (chain[i]->ntype == LP_FC2) {
      fprintf(fl, ") ");
      print(fl, chain[i]->vec[2], failed);
    }
    fprintf(fl, ")");
  }
  free(chain);
}

static void print(FILE *fl, lp_node *tree, int *failed) {
  lp_item *head = tree->lnd;  
  switch(tree->ntype) {
    case LP_ARG0:
      fprintf(fl, "(args)");
      break;
    case LP_ARG1:
      fprintf(fl, "(args ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");        
      break;      
    case LP_ASSN:
      fprintf(fl, "(= ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;
    case LP_BRAK:
      fprintf(fl, "(bracket ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;      
    case LP_DO:
      fprintf(fl, "(do ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;      
    case LP_ELIF:
      fprintf(fl, "(elseif ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " (then ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, "))");
      break;      
    case LP_FBOD1:
      fprintf(fl, "(fbody ");
      fprintf(fl, "(fargs)");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");                      
      break;
    case LP_FBOD2:
      fprintf(fl, "(fbody ");
      fprintf(fl, "(fargs ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");              
      break;      
    case LP_BOP:
    case LP_FC1:
    case LP_FC2:
      pp_chain(fl, tree, failed);
      break;
    case LP_FDEF:
      fprintf(fl, "(func ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");            
      break;
    case LP_FLD1:
    case LP_FLD2:
      fprintf(fl, "(field ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;      
    case LP_FOR1:
      fprintf(fl, "(for (= ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[2], failed);      
      fprintf(fl, ")");
      fprintf(fl, "(do ");
      print(fl, tree->vec[3], failed);
      fprintf(fl, "))");
      break;      
    case LP_FOR2:
      fprintf(fl, "(for (= ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[2], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[3], failed);            
      fprintf(fl, ")");
      fprintf(fl, "(do ");
      print(fl, tree->vec[4], failed);
      fprintf(fl, "))");
      break;
    case LP_FOR3:
      fprintf(fl, "(for (in ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      fprintf(fl, "(do ");
      print(fl, tree->vec[2], failed);
      fprintf(fl, "))");
      break;      
    case LP_FUNC:
      fprintf(fl, "(func ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;
    case LP_GOTO:
      fprintf(fl, "(goto ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;
    case LP_IF1:
      fprintf(fl, "(if ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;            
    case LP_IF2:
      fprintf(fl, "(if ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, "(else ");
      print(fl, tree->vec[2], failed);
      fprintf(fl, "))");
      break;            
    case LP_IF3:
      fprintf(fl, "(if ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[2], failed);
      fprintf(fl, ")");
      break;            
    case LP_IF4:
      fprintf(fl, "(if ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[2], failed);
      fprintf(fl, "(else ");
      print(fl, tree->vec[3], failed);
      fprintf(fl, "))");
      break;            
    case LP_KY1:
    case LP_KY2:
      fprintf(fl, "(key ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;            
    case LP_LABL:
      fprintf(fl, "(label ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;
    case LP_LFUNC:
      fprintf(fl, "(lfunc ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;            
    case LP_LOCA:
      fprintf(fl, "(local (= ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, "))");
      break;            
    case LP_LOCL:
      fprintf(fl, "(local ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;
    case LP_MEMB:
      fprintf(fl, "(: ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");      
      break;
    case LP_REPEAT:
      fprintf(fl, "(repeat ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;
    case LP_RETN0:
      fprintf(fl, "(return)");
      break;
    case LP_RETN1:
      fprintf(fl, "(return ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");        
      break;
    case LP_TBL0:
      fprintf(fl, "(table)");
      break;
    case LP_TBL1:
      fprintf(fl, "(table ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");        
      break;      
    case LP_WHILE:
      fprintf(fl, "(while ");
      print(fl, tree->vec[0], failed);
      fprintf(fl, " ");
      print(fl, tree->vec[1], failed);
      fprintf(fl, ")");
      break;            
    case LP_ELST:
    case LP_FLST:
    case LP_IFLST:
      while (head != NULL) {
        print(fl, head->nd, failed);
        if (head->next != NULL) {
          fprintf(fl, " ");          
        }        
        head = head->next;
      }
      break;
    case LP_SLST:
      while (head != NULL) {
        print(fl, head->nd, failed);
        if (head->next != NULL) {
          fprintf(fl, "\n");          
        }
        head = head->next;
      }
      break;      
    case LP_UOP:
      fprintf(fl, "(%s ", tree->op);
      print(fl, tree->vec[0], failed);
      fprintf(fl, ")");
      break;
    case LP_BRK:
      fprintf(fl, "(break)");
      break;            
    case LP_BOOL:
    case LP_ELLI:
      fprintf(fl, "%s", tree->val);
      break;
    case LP_NAME:
    case LP_NUM:
    case LP_STR:
      fwrite(tree->val, 1, tree->len, fl);
      break;
    default:
      fprintf(fl, "pp_sexp: Serious problem!\n");
      break;
  }
}

int pp_sexp(FILE *fl, lp_node *tree) {
  int failed = 0;
  print(fl, tree, &failed);
  return failed;
}
