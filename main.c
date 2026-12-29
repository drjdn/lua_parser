//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <string.h>
#include "parser.h"
#include "scan_utils.h"
#include "scan.h"
#include "driver.h"


// If set tests the lexer
#ifdef YYLEX

int main(int argc, char **argv) {
  int tok;
  yyscan_t sc;  
  YYSTYPE val;
  YYLTYPE loc;
  sdata sd = SDATA_INIT;

  yylex_init(&sc);  

  FILE *infile = fopen(argv[1], "rt");
  yyset_in(infile, sc);
  yyset_extra(&sd, sc);

  while ((tok=yylex(&val, &loc, sc))) {  
     fprintf(stdout, "%03d %-13.13s: %s  loc: (%d,%d)\n", tok, TokenName(tok),
             yyget_text(sc), loc.first_line, loc.first_column);
  }
  yylex_destroy(sc);
  fclose(infile);
  return 0;
}

#else

int main(int argc, char **argv) {
  lp_module *mod;
  int res;
  char out = 0;

  if (argc == 2 || argc == 3) {
    if (strcmp(argv[1], "-sexp") == 0) {
      out = 's';
    }
    else if (strcmp(argv[1], "-lua") == 0) {
      out = 'l';
    }
    else if (strcmp(argv[1], "-bc") == 0) {
      out = 'b';
    }
    else if (strcmp(argv[1], "-bcs") == 0) {
      out = 'B';
    }
    else {
      fprintf(stderr, "%s: unknown option '%s'\n", argv[0], argv[1]);
    }
  }
  if (out == 0) {
    fprintf(stderr, "Usage: %s -lua|-sexp|-bc|-bcs [file]\n"
                    "  -lua   pretty print\n"
                    "  -sexp  print s-expressions\n"
                    "  -bc    write LuaJIT bytecode\n"
                    "  -bcs   write LuaJIT bytecode without debug info\n"
                    "Reads from stdin if no file is given\n", argv[0]);
    return 1;
  }

  mod = argc == 3 ? new_mod_from_file(argv[2]) : new_mod_from_stdin();
  if (mod == NULL) {
    perror(argc == 3 ? argv[2] : "stdin");
    return 1;
  }
  res = parse_mod(mod, out);
  delete_mod(mod);
  if (res == 0 && (fflush(stdout) != 0 || ferror(stdout))) {
    fprintf(stderr, "%s: error writing output\n", argv[0]);
    res = 1;
  }
  return res;
}

#endif
