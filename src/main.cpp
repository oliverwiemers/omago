// omago: the command line a key binding runs. It hands its words to the
// running daemon (omago-daemon) and prints the answer; see client.h.

#include "client.h"

int main(int argc, char *argv[]) { return Client::main(argc, argv); }
