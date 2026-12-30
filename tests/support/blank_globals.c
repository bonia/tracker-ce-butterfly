// Room for the big global objects of the firmware, filled with zeros. A test defines the few
// functions of them that are called.
#define BLANK(name, size) _Alignas(64) char name[size]

BLANK(newFileManager, 1 << 20);
BLANK(voiceStreamManager, 1 << 20);
BLANK(engine, 1 << 20);
BLANK(sequencer, 4 << 20);
BLANK(recorder, 1 << 16);
BLANK(mtPopups, 1 << 16);
