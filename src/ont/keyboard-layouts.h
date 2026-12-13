#ifndef KEYBOARD_LAYOUTS_H
#define KEYBOARD_LAYOUTS_H

typedef enum { KEY_CHAR, KEY_SHIFT, KEY_FLIP, KEY_MODE, KEY_DELETE } key_role;

typedef struct {
  uint8_t role;
  char    glyph; // KEY_CHAR: the char typed, upper case (' ' is a space key); else just what's drawn
  uint8_t units; // width: the row is scaled to the screen, 0 ends a row
} kbd_key;

#define KBD_ROW_MAX  12
#define KBD_ROWS_MAX  5

typedef struct {
  kbd_key rows[KBD_ROWS_MAX][KBD_ROW_MAX];
  bool    letters; // shift applies, and typing gives lower case unless shifted
  bool    alt;     // the "B" page: KEY_FLIP shows lit
  uint8_t flip;    // page KEY_FLIP goes to
  uint8_t mode;    // page KEY_MODE goes to
  uint8_t after;   // page to go to after a char is typed
} kbd_pg;

typedef struct {
  uint8_t       units;     // row width in key units
  uint8_t       rows;
  uint8_t       key_h;
  uint8_t       text_size;
  const kbd_pg* pages;     // page 0 is the first shown
} kbd_layout;

#define SPACE(n) { KEY_CHAR,   ' ', n }

#define CH(c)    { KEY_CHAR,   c,   1 }
#define DEL(c)   { KEY_DELETE, c,   1 }
#define SHIFT(c) { KEY_SHIFT,  c,   1 }
#define MODE(c)  { KEY_MODE,   c,   1 }

#define FLIP(c)  { KEY_FLIP,   c,   1 }

// -------------------- Smartwatch: 5 columns on a 240 wide screen --------------------

enum { W_LET_A, W_LET_B, W_SYM_A, W_SYM_B, W_NUM_A, W_NUM_B };

static const kbd_pg watch_pages[] = {

  [W_LET_A] = { .letters = true, .flip = W_LET_B, .mode = W_SYM_A, .after = W_LET_A, .rows = {
    { CH('E'),   CH('R'), CH('T'),    CH('I'), CH('O')  },
    { CH('A'),   CH('S'), CH('D'),    CH('G'), CH('H')  },
    { CH('C'),   CH('B'), CH('N'),    CH('M'), FLIP('>') },
    { MODE('^'), DEL('#'), SPACE(2),  SHIFT('^') } } },

  [W_LET_B] = { .letters = true, .alt = true, .flip = W_LET_A, .mode = W_SYM_A, .after = W_LET_A, .rows = {
    { CH('Q'),   CH('W'), CH('Y'),    CH('U'), CH('P')  },
    { CH('F'),   CH('J'), CH('K'),    CH('L'), SPACE(1) },
    { SPACE(1),  CH('Z'), CH('X'),    CH('V'), FLIP('<') },
    { MODE('^'), DEL('#'), SPACE(2),  SHIFT('^') } } },

  [W_SYM_A] = { .flip = W_SYM_B, .mode = W_NUM_A, .after = W_LET_A, .rows = {
    { CH('+'),   SPACE(1), CH('('), CH(')'), CH('-')  },
    { CH('/'),   CH('\''), CH('#'), CH('@'), CH('*')  },
    { CH('%'),   CH('!'),  CH(';'), CH(':'), FLIP('>') },
    { MODE('^'), DEL('#'), CH(','), CH('.'), CH('~')  } } },

  [W_SYM_B] = { .alt = true, .flip = W_SYM_A, .mode = W_NUM_A, .after = W_LET_A, .rows = {
    { CH('^'),   CH('&'),  CH('['), CH(']'), CH('_')  },
    { SPACE(1),  CH('"'),  CH('{'), CH('}'), CH('~')  },
    { SPACE(1),  CH('?'),  CH('<'), CH('>'), FLIP('<') },
    { MODE('^'), DEL('#'), CH(','), CH('.'), CH('~')  } } },

  [W_NUM_A] = { .flip = W_NUM_B, .mode = W_LET_A, .after = W_NUM_A, .rows = {
    { CH('+'),   CH('1'),  CH('2'), CH('3'), CH('-')  },
    { CH('/'),   CH('4'),  CH('5'), CH('6'), CH('*')  },
    { CH('%'),   CH('7'),  CH('8'), CH('9'), FLIP('>') },
    { MODE('^'), DEL('#'), CH('0'), CH('.'), CH('=')  } } },

  [W_NUM_B] = { .alt = true, .flip = W_NUM_A, .mode = W_LET_A, .after = W_NUM_A, .rows = {
    { CH('^'),   CH('1'),  CH('2'), CH('3'), CH('e')  },
    { SPACE(1),  CH('4'),  CH('5'), CH('6'), SPACE(1) },
    { SPACE(1),  CH('7'),  CH('8'), CH('9'), FLIP('<') },
    { MODE('^'), DEL('#'), CH('0'), CH('.'), CH('=')  } } },
};

static const kbd_layout watch_layout = {
  .units = 5, .rows = 4, .key_h = 34, .text_size = 4, .pages = watch_pages
};


// -------------------- Tab5: 20 units across 640, full QWERTY --------------------

#undef  CH
#undef  DEL
#undef  SHIFT
#undef  MODE

#define CH(c)    { KEY_CHAR,   c, 2 }
#define DEL(c)   { KEY_DELETE, c, 2 }
#define SHIFT(c) { KEY_SHIFT,  c, 2 }
#define MODE(c)  { KEY_MODE,   c, 2 }

enum { T_LET, T_SYM };

static const kbd_pg tab5_pages[] = {

  [T_LET] = { .letters = true, .mode = T_SYM, .after = T_LET, .rows = {
    { CH('1'), CH('2'), CH('3'), CH('4'), CH('5'), CH('6'), CH('7'), CH('8'), CH('9'), CH('0') },
    { CH('Q'), CH('W'), CH('E'), CH('R'), CH('T'), CH('Y'), CH('U'), CH('I'), CH('O'), CH('P') },
    { CH('A'), CH('S'), CH('D'), CH('F'), CH('G'), CH('H'), CH('J'), CH('K'), CH('L'), DEL('<') },
    { SHIFT('^'), CH('Z'), CH('X'), CH('C'), CH('V'), CH('B'), CH('N'), CH('M'), CH(','), CH('.') },
    { MODE('#'), CH('-'), SPACE(10), CH('\''), CH('!'), CH('?') } } },

  [T_SYM] = { .mode = T_LET, .after = T_LET, .rows = {
    { CH('!'), CH('@'), CH('#'), CH('$'), CH('%'), CH('^'), CH('&'), CH('*'), CH('('), CH(')') },
    { CH('`'), CH('~'), CH('-'), CH('_'), CH('='), CH('+'), CH('['), CH(']'), CH('{'), CH('}') },
    { CH('\\'), CH('|'), CH(';'), CH(':'), CH('"'), CH('<'), CH('>'), CH('/'), CH('?'), DEL('<') },
    { CH(','), CH('.'), CH('\''), CH('!'), CH('?'), CH(';'), CH(':'), CH('-'), CH('"'), CH('/') },
    { MODE('#'), SPACE(18) } } },
};

static const kbd_layout tab5_layout = {
  .units = 20, .rows = 5, .key_h = 38, .text_size = 4, .pages = tab5_pages
};

#endif
