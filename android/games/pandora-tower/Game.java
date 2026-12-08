package io.github.regirex.typhoon;

/** Pandora's Tower: what the shared app needs to know about this game. */
final class Game {
    static final String NAME = "Pandora's Tower";
    static final String DISC_ID = "SX3EXJ";                 // North America
    /** Offers a choice of Vulkan driver in the settings. */
    static final boolean VULKAN = true;
    /** Set before the game starts. */
    static final String[] ENV = {};
    /**
     * key, label, then value and its text in turn; the first value is the default.
     * The keys are the ones the Linux menu writes (menu.cpp, wiiboot.cpp, pandora.cpp), so the
     * runtime reads them the same way. Not here: graphics card and screen pixels (PC only).
     */
    static final String[][] OPTIONS = {
        {"renderer", "Graphics", "vulkan", "Vulkan", "gl", "OpenGL ES (if Vulkan has trouble)"},
        {"resolution", "Internal resolution", "2", "960 lines (2x)", "3", "1440 lines (3x)", "1", "480 lines (Wii)"},
        {"fps", "Unlock Frame Cap", "0", "60 (normal)", "90", "90", "120", "120"},
        {"smooth", "Frame generation (a picture in between, off with the cap raised)", "off", "Off", "on", "On"},
        {"prepare", "Prepare all shaders (longer start, fewer pauses)", "on", "On", "off", "Off"},
        {"aniso", "Sharper slanted textures", "1", "Off (Wii)", "4", "4x", "16", "16x"},
        {"face_buttons", "Face buttons", "swapped", "A and B, X and Y exchanged", "position", "As the device reports them"},
        {"drawing", "OpenGL ES drawing", "batched", "Fast", "plain", "Older, slower (to compare)"},
    };
}
