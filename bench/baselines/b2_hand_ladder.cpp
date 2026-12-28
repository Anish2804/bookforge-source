// B2: competent hand-tuned bitmap ladder with indexed queues.
#include "../kernel.hpp"
#include "bookforge/book/hand_ladder.hpp"
int main(int argc, char** argv) { return bf::bench::main<bf::HandLadder>(argc, argv); }
