// wiikit runtime: the settings menu shown before a game starts (menu.cpp).
//
// The runtime's own settings and the ones a port adds (menu_add, from a static
// object) are one list, kept in a text file as "key = value" lines. Nothing
// here acts on a setting: whoever owns one asks for its value.
#pragma once
#include <string>
#include <utility>
#include <vector>

struct MenuOption {
    std::string key, label, help;
    std::vector<std::pair<std::string, std::string>> choices;   // value in the file, text in the menu
    std::string def;
};
struct MenuAdd { MenuAdd(MenuOption o); };          // static: a port's own setting, after the runtime's
struct MenuName { MenuName(const char* name); };    // static: the game's name, where the disc's own is not good enough

void menu_load(const std::string& path);            // the settings file; without this call every value is ""
std::string menu_value(const char* key);
// Shows the menu and writes the file. False if it was closed without starting the game.
bool menu_run(const std::string& title, const std::string& fonts_dir);
// Linux with a second, NVIDIA graphics card: start this program again on the card
// chosen, as that is fixed when the graphics library loads. Returns if it is right already.
void menu_pick_gpu(char** argv);
