package io.github.regirex.typhoon;

/** The Last Story: what the shared app needs to know about this game. */
final class Game {
    static final String NAME = "The Last Story";
    static final String DISC_ID = "SLSEXJ";                 // North America
    /** Offers a choice of Vulkan driver in the settings. */
    static final boolean VULKAN = false;
    /** Set before the game starts, for its log. */
    static final String[] ENV = {"TLS_HITCH", "1"};        // frames later than 50 ms
    /** key, label, then value and its text in turn; the first value is the default. */
    static final String[][] OPTIONS = {
        {"resolution", "Internal resolution", "2", "960 lines (2x)", "3", "1440 lines (3x)", "1", "480 lines (Wii)"},
        {"aniso", "Sharper slanted textures", "1", "Off (Wii)", "4", "4x", "16", "16x"},
        {"focus_blur", "Focus blur", "on", "On (Wii)", "off", "Off"},
        {"motion_blur", "Motion blur", "on", "On (Wii)", "off", "Off"},
        {"glow", "Glow", "on", "On (Wii)", "off", "Off"},
        {"face_buttons", "Face buttons", "swapped", "A and B, X and Y exchanged", "position", "As the device reports them"},
        {"drawing", "Drawing", "batched", "Fast", "plain", "Older, slower (to compare)"},
    };
}
