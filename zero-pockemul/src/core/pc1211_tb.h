// pc1211_tb.h - Qt-free port of PockEmul's CTinyBasic (tinybasic/tinybasic.cpp),
// the Tiny Basic interpreter used by the SHARP PC-1211 machine model.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "qtc.h"

namespace pz {

#define kRamSize 1800
#define INPUTOUTPUT_IN 2
#define INPUTOUTPUT_UNKNOWN 6
#define VAR_TYPE double
#define VAR_SIZE sizeof(VAR_TYPE)
#define STACK_SIZE (sizeof(struct stack_for_frame) * 5)
#define TB_PI 3.141592653

// PockEmul Keyb.h scancodes used by tinybasic.cpp
#define K_BS 0xd6
#define K_LA 0x06
#define K_RA 0x07

struct stack_for_frame {
    char frame_type;
    char for_var;
    VAR_TYPE terminal;
    VAR_TYPE step;
    unsigned char *current_line;
    unsigned char *txtpos;
};

struct stack_gosub_frame {
    char frame_type;
    unsigned char *current_line;
    unsigned char *txtpos;
};

typedef unsigned short LINENUM;

// PockEmul Ctimer subset: state counter at freq states/sec.
struct TbTimer {
    uint64_t state;
    int freq;
    TbTimer() : state(0), freq(192000) {}
    int msElapsed(uint64_t ref) const { return (int)((state - ref) * 1000ULL / (uint64_t)freq); }
    int initTP(int) { return 0; }
    bool GetTP(int) { return false; }
};

// Host hooks the Tiny Basic interpreter calls on the machine (implemented by Pc1211Vm).
class Pc1211Core {
public:
    TbTimer timer;
    virtual ~Pc1211Core() {}
    virtual void fillSoundBuffer(int) {}
    virtual void print(unsigned char) {}
    virtual void ClearInputBuffer() {}
};

class TinyBasic {
public:
    enum DEVICE { DISPLAY, PRINTER };
    enum ExpTYP { NUMERIC, STRING, UNDEFINED };
    enum Mode { RUN, PRO, RESERVE, DEF };
    enum NEXT_STEP {
        WARMSTART, PROMPT, DIRECT, QHOW, EXECLINE,
        EXECNEXTLINE, INTERPERATEATTXTPOS,
        FILES, LIST, CHAIN, LOAD, MEM, QWHAT, QSORRY, SAVE, NEXT, ASSIGNMENT,
        UNIMPLEMENTED, GOSUB, GOSUB_RETURN, FORLOOP, INPUT, INPUT_CR, INPUT_NEXT, PRINT, POKE, BYE, GETLN, GETLN_END,
        RUN_NEXT_STATEMENT, LIST_NEXT, LIST_PREV,
        BEEP
    };
    enum KEYWORD_TYPE { ALL, KEYWORD, OPE, FUNC, FOR_TO, FOR_STEP };

    NEXT_STEP nextStep;
    Mode runMode;

    explicit TinyBasic(Pc1211Core *pc);

    bool init(void);
    bool exit(void);
    void step(void);
    void Reset(void);

    Pc1211Core *pPC1211;
    TbTimer *pTIMER;

    QByteArray commandBuffer;
    QByteArray backupCommandBuffer;
    QByteArray outputBuffer;
    QByteArray inputBuffer;

    void inputChar(uint8_t c);
    void outputChar(QByteArray ba);
    void clearOutput();
    void outchar(unsigned char c, DEVICE output = DISPLAY);
    void ignore_blanks();
    void scantable(unsigned char *table, KEYWORD_TYPE type = KEYWORD);
    int isValidFnChar(char c);
    unsigned char *filenameWord();
    void line_terminator(DEVICE output = DISPLAY);
    void setup();
    unsigned char breakcheck();
    int inchar();
    unsigned short testnum();
    void pushb(unsigned char b);
    unsigned char popb();
    void printnum(VAR_TYPE num, int size = 8, DEVICE output = DISPLAY);
    void printUnum(unsigned int num);
    void printmsgNoNL(const unsigned char *msg, DEVICE output = DISPLAY);
    void loop();
    VAR_TYPE expression(ExpTYP type = NUMERIC);
    unsigned char print_quoted_string(DEVICE output = DISPLAY);
    unsigned char *findline(double);
    void toUppercaseBuffer();
    void printline(DEVICE output = DISPLAY);
    VAR_TYPE expr5(ExpTYP type = NUMERIC);
    VAR_TYPE expr4(ExpTYP type = NUMERIC);
    VAR_TYPE expr3(ExpTYP type = NUMERIC);
    VAR_TYPE expr2(ExpTYP type = NUMERIC);
    void printmsg(const unsigned char *msg);
    void getln(char prompt);

    unsigned char *start;
    unsigned char *newEnd;
    unsigned char linelen;
    bool isDigital;
    bool alsoWait;
    int val;

    unsigned char var_for;
    VAR_TYPE initial_for, step_for, terminal_for;

    bool breakFlag;
    bool waitForRTN;

    void go_MEM();
    void go_NEW();
    void go_RUN();
    void go_LIST(LINENUM lineNb = 0);
    void go_LIST_NEXT();
    void go_LIST_PREV();
    void go_PRINT();
    void go_USING();
    void go_GOTO();
    void go_SAVE();
    void go_RETURN();
    void go_NEXT();
    void go_GOSUB();
    void go_FORLOOP();
    void go_IF();
    void go_INPUT();
    void go_ASSIGNMENT();
    void go_BEEP(bool initial = true);
    void go_PAUSE();

    unsigned char program[kRamSize];
    unsigned char *txtpos, *list_line;
    unsigned char expression_error;
    unsigned char *tempsp;

    enum ANGLE_MODE { DEGREE, RADIAN, GRAD };
    ANGLE_MODE angleMode;
    double convertToRad(double angle);
    void convertLine();
    void convertLineImpl();

    int cursorPos;
    void switchMode();
    bool inputMode;
    uint64_t waitState;
    bool pauseFlag;

    QMap<LINENUM, unsigned char *> lineMap;
    QMap<QByteArray, unsigned char *> lineDefMap;
    void scanLines();
    bool inLIST;
    LINENUM linenum;

    QMap<unsigned short, QByteArray> keywordsMap;

    bool inhibitOutput;
    bool runAfterLoad;
    bool triggerRun;
    bool table_original;

    unsigned char *stack_limit;
    unsigned char *program_start;
    unsigned char *program_end;
    unsigned char *stack;
    unsigned char *variables_begin;
    unsigned char *current_line;
    unsigned char *sp;
    void LoadTable(unsigned char *table);
    double convertFromRad(double angle);

    QByteArray usingFormat;
    int errorNumber;
    int nbBeep, beepTP;
    bool running;

    bool CheckRunnig();
    bool CheckMode(Mode mode);
    bool expAlpha;
    ExpTYP checkType(double *var);
    void printVar(double e, DEVICE output = DISPLAY);
    bool leftPosition;
    bool processingInput;
    LINENUM labelLineNum;
    DEVICE printMode;
};

} // namespace pz