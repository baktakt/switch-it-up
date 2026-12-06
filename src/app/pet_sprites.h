// The pixel art of the mascots, drawn by hand as rows of letters.
//
// Every letter is one pixel and names a colour of the palette in mascot.cpp,
// a dot is see-through. A mascot is put together from a few of these pieces
// (tail, ears, head, eyes, mouth), so it can blink, bob and wag by moving or
// swapping a piece instead of redrawing the whole picture.
//
// Every row of a piece has the same length; the unit tests check that.
#pragma once

namespace siu {
namespace sprites {

// One row of pixels per line, whatever the formatter thinks.
// clang-format off

// ---------------------------------------------------------------------------
// Dog: a black Griffon Belge. Domed head, small ears that tip forward, big
// round eyes, a button nose and a lot of beard.
// ---------------------------------------------------------------------------

const char* const kDogHead[] = {
    "......oooooo......",
    "....oobbbbbboo....",
    "...obbbbbbbbbbo...",
    "..obbbbbbbbbbbbo..",
    "..obgggbbbbgggbo..",
    ".obbbbbbbbbbbbbbo.",
    ".obbbbbbbbbbbbbbo.",
    ".obbbbbbggbbbbbbo.",
    ".obbbbbgnngbbbbbo.",
    "obbbbbggnnggbbbbbo",
    "obgggggoooogggggbo",
    "obghgggggggggghgbo",
    "obgghggghhggghggbo",
    ".oghgghgggghgghgo.",
    ".ogghgghgghgghggo.",
    "..ogogghgghggogo..",
    "...o.oogoogoo.o...",
};

const char* const kDogEar[] = {
    "ooo..",
    "obbo.",
    "obbbo",
    "obgbo",
    ".obo.",
    "..o..",
};

const char* const kDogEarUp[] = {
    "oo...",
    "obo..",
    "obbo.",
    "obgbo",
    "obbbo",
    ".obbo",
    "..oo.",
};

const char* const kDogEye[] = {
    ".ee.",
    "epwe",
    "eppe",
    ".ee.",
};

const char* const kDogEyeShut[] = {
    "....",
    "....",
    "hhhh",
    "....",
};

const char* const kDogMouth[] = {
    "oooo",
    "otto",
    ".tt.",
};

const char* const kDogTail0[] = {
    ".oo.",
    "obo.",
    "obo.",
    "obo.",
    "oo..",
};

const char* const kDogTail1[] = {
    "..oo",
    ".obo",
    "obo.",
    "obo.",
    "oo..",
};

const char* const kDogTail2[] = {
    "....",
    "..oo",
    ".obo",
    "obbo",
    "ooo.",
};

// ---------------------------------------------------------------------------
// Cat: a Siamese. Cream face, dark mask and ears, blue eyes.
// ---------------------------------------------------------------------------

const char* const kCatHead[] = {
    "....oooooooooo....",
    "..ooccccccccccoo..",
    ".occcccccccccccco.",
    ".occccccddcccccco.",
    ".occcccddddccccco.",
    ".occccddddddcccco.",
    "occcccddddddccccco",
    "occccddddddddcccco",
    "occccdddttdddcccco",
    "occcccddkkddccccco",
    ".occccdkddkdcccco.",
    "..occccddddcccco..",
    "...ooccccccccoo...",
    ".....oooooooo.....",
};

const char* const kCatEar[] = {
    "o.....",
    "oo....",
    "odo...",
    "odto..",
    "odtdo.",
    "oddddo",
};

const char* const kCatEarUp[] = {
    "o.....",
    "oo....",
    "odo...",
    "odo...",
    "odto..",
    "odtdo.",
    "oddddo",
};

const char* const kCatEye[] = {
    ".uu.",
    "upwu",
    "upuu",
    ".uu.",
};

const char* const kCatEyeShut[] = {
    "....",
    "....",
    "oooo",
    "....",
};

const char* const kCatMouth[] = {
    "oooo",
    "otto",
    ".oo.",
};

const char* const kCatTail0[] = {
    ".oo..",
    "odo..",
    "odo..",
    "odo..",
    ".odo.",
    ".odo.",
    "..odo",
    "..odo",
    "..oo.",
};

const char* const kCatTail1[] = {
    "..oo.",
    ".odo.",
    ".odo.",
    ".odo.",
    ".odo.",
    "..odo",
    "..odo",
    "..odo",
    "..oo.",
};

const char* const kCatTail2[] = {
    "...oo",
    "..odo",
    "..odo",
    "..odo",
    "..odo",
    "..odo",
    "..odo",
    "..odo",
    "..oo.",
};

// ---------------------------------------------------------------------------
// Neither: a little boombox in the colour of the screen. The reels of its
// tape are the eyes, the speakers thump and the antenna does the wagging.
// ---------------------------------------------------------------------------

const char* const kBoxBody[] = {
    "oooooooooooooooooooo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "oAAAAAAAAAAAAAAAAAAo",
    "osssssssssssssssssso",
    "oooooooooooooooooooo",
    ".oo..............oo.",
};

const char* const kBoxHandle[] = {
    ".oooooooooo.",
    "oo........oo",
    "oo........oo",
    "oo........oo",
};

const char* const kBoxWindow[] = {
    "oooooooo",
    "owwwwwwo",
    "owwwwwwo",
    "owwwwwwo",
    "oooooooo",
};

const char* const kBoxWindowRec[] = {
    "oooooooo",
    "okkkkkko",
    "okkkkkko",
    "okkkkkko",
    "oooooooo",
};

const char* const kBoxSpeaker[] = {
    ".ooo.",
    "okkko",
    "okhko",
    "okkko",
    ".ooo.",
};

const char* const kBoxSpeakerThump[] = {
    ".ooo.",
    "ohhho",
    "ohwho",
    "ohhho",
    ".ooo.",
};

// The reels: two frames to turn, one to blink.
const char* const kBoxEye[] = {
    "p.",
    ".p",
};

const char* const kBoxEyeTurned[] = {
    ".p",
    "p.",
};

// The reels glow red on the dark window while the boombox records.
const char* const kBoxEyeRec[] = {
    "r.",
    ".r",
};

const char* const kBoxEyeRecTurned[] = {
    ".r",
    "r.",
};

const char* const kBoxEyeShut[] = {
    "..",
    "pp",
};

const char* const kBoxMouth[] = {
    "oooo",
    "otto",
    ".oo.",
};

const char* const kBoxSmile[] = {
    "o..o",
    ".oo.",
};

const char* const kBoxLamp[] = {
    "oooo",
    "owwo",
    "oooo",
};

const char* const kBoxTail0[] = {
    "t....",
    "o....",
    ".o...",
    ".o...",
    "..o..",
    "..o..",
};

const char* const kBoxTail1[] = {
    "..t..",
    "..o..",
    "..o..",
    "..o..",
    "..o..",
    "..o..",
};

const char* const kBoxTail2[] = {
    "....t",
    "....o",
    "...o.",
    "...o.",
    "..o..",
    "..o..",
};

// ---------------------------------------------------------------------------
// Headphones, worn by the dog and the cat while recording.
// ---------------------------------------------------------------------------

const char* const kHeadphones[] = {
    "....oooooooooooo....",
    "...orrrrrrrrrrrro...",
    "..oro..........oro..",
    ".oro............oro.",
    ".oro............oro.",
    "ooro............oroo",
    "orro............orro",
    "orro............orro",
    "orro............orro",
    "orro............orro",
    "ooo..............ooo",
};

// clang-format on

// Every piece, for the checks in tests/tests.cpp.
struct Piece {
    const char* name;
    const char* const* rows;
    int height;
};

#define SIU_PIECE(piece) \
    { #piece, piece, static_cast<int>(sizeof(piece) / sizeof(piece[0])) }
const Piece kPieces[] = {
    SIU_PIECE(kDogHead),    SIU_PIECE(kDogEar),       SIU_PIECE(kDogEarUp),   SIU_PIECE(kDogEye),
    SIU_PIECE(kDogEyeShut), SIU_PIECE(kDogMouth),     SIU_PIECE(kDogTail0),   SIU_PIECE(kDogTail1),
    SIU_PIECE(kDogTail2),   SIU_PIECE(kCatHead),      SIU_PIECE(kCatEar),     SIU_PIECE(kCatEarUp),
    SIU_PIECE(kCatEye),     SIU_PIECE(kCatEyeShut),   SIU_PIECE(kCatMouth),   SIU_PIECE(kCatTail0),
    SIU_PIECE(kCatTail1),   SIU_PIECE(kCatTail2),     SIU_PIECE(kBoxBody),    SIU_PIECE(kBoxHandle),
    SIU_PIECE(kBoxWindow),  SIU_PIECE(kBoxWindowRec), SIU_PIECE(kBoxSpeaker), SIU_PIECE(kBoxSpeakerThump),
    SIU_PIECE(kBoxEye),     SIU_PIECE(kBoxEyeTurned), SIU_PIECE(kBoxEyeRec),  SIU_PIECE(kBoxEyeRecTurned),
    SIU_PIECE(kBoxEyeShut), SIU_PIECE(kBoxMouth),     SIU_PIECE(kBoxSmile),   SIU_PIECE(kBoxLamp),
    SIU_PIECE(kBoxTail0),   SIU_PIECE(kBoxTail1),     SIU_PIECE(kBoxTail2),   SIU_PIECE(kHeadphones),
};
#undef SIU_PIECE

}  // namespace sprites
}  // namespace siu
