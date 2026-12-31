/*
 * What the page PC STATUS shows, and what its buttons mean. Without 3DS
 * headers, so that tests/ can check it on a PC.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pc_status {

// The messages, as in host/remote.py
constexpr char MAGIC[] = {'3', 'P', 'C', 'S'};
constexpr char SIGNED[] = "cemu-3ds-stream order ";
constexpr size_t NUMBER_SIZE = 16;
constexpr size_t SWITCHES = 4;

struct Line {
    int level = 0; // 1 is a warning, 2 is worse
    std::string title, text;
};

struct Answer {
    uint8_t number[NUMBER_SIZE] = {}; // to sign with the next order
    bool full = false; // without the rest, the PC first wants to know who asks
    char line = '-', saver = '-', hours = '-', sleeps = '0';
    std::vector<Line> lines;
};

inline bool read_answer(const uint8_t *data, size_t size, Answer &answer) {
    size_t at = sizeof(MAGIC) + NUMBER_SIZE;
    if (size < at || memcmp(data, MAGIC, sizeof(MAGIC)) != 0) {
        return false;
    }
    answer = Answer();
    memcpy(answer.number, data + sizeof(MAGIC), NUMBER_SIZE);
    if (size < at + SWITCHES) {
        return true;
    }
    answer.full = true;
    answer.line = data[at];
    answer.saver = data[at + 1];
    answer.hours = data[at + 2];
    answer.sleeps = data[at + 3];
    std::string text(reinterpret_cast<const char *>(data) + at + SWITCHES,
                     size - at - SWITCHES);
    for (size_t start = 0; start < text.size();) {
        size_t end = std::min(text.find('\n', start), text.size());
        size_t tab = std::min(text.find('\t', start), end);
        Line line;
        line.level = std::clamp(text[start] - '0', 0, 2);
        line.title = text.substr(start + 1, tab > start ? tab - start - 1 : 0);
        line.text = tab < end ? text.substr(tab + 1, end - tab - 1) : "";
        answer.lines.push_back(line);
        start = end + 1;
    }
    return true;
}

// What is on the page besides the answer
struct View {
    enum { ASKING, SILENT, REFUSED, OPEN } state = ASKING;
    Answer answer;
    char pending = 0;         // the order that the PC has not followed yet
    bool really_sleep = false; // one tap was not enough for this
};

struct Button {
    int x, y, width;
    char order; // 0 leads back to the menu
};
constexpr int BUTTON_HEIGHT = 40;
constexpr Button BUTTONS[] = {{0, 120, 160, 'L'},
                              {160, 120, 160, 'P'},
                              {0, 160, 160, 'H'},
                              {160, 160, 160, 'Z'},
                              {0, 200, 320, 0}};

inline const Button *button_at(int x, int y) {
    for (const Button &b : BUTTONS) {
        if (x >= b.x && x < b.x + b.width && y >= b.y &&
            y < b.y + BUTTON_HEIGHT) {
            return &b;
        }
    }
    return nullptr;
}

// What a tap on a switch asks for, or 0 if it does nothing
inline char next_value(const Answer &answer, char order) {
    auto toggle = [](char now) -> char {
        return now == '0' ? '1' : now == '1' ? '0' : 0;
    };
    switch (order) {
    case 'L':
        return toggle(answer.line);
    case 'P':
        return toggle(answer.saver);
    case 'H':
        return answer.hours == '1' ? '3' : answer.hours == '3' ? '1' : 0;
    case 'Z':
        return '1';
    default:
        return 0;
    }
}

inline char current_value(const Answer &answer, char order) {
    switch (order) {
    case 'L':
        return answer.line;
    case 'P':
        return answer.saver;
    case 'H':
        return answer.hours;
    case 'Z':
        return answer.sleeps;
    default:
        return 0;
    }
}

inline std::string label(const View &view, char order) {
    auto position = [](char c) {
        return c == '1' ? "on" : c == '0' ? "off" : "-";
    };
    switch (order) {
    case 'L':
        return std::string("Status line: ") + position(view.answer.line);
    case 'P':
        return std::string("Save power: ") + position(view.answer.saver);
    case 'H':
        return std::string("Wait for 3DS: ") + view.answer.hours + " h";
    case 'Z':
        return view.really_sleep ? "Tap again to sleep" : "Send PC to sleep";
    default:
        return "BACK";
    }
}

// The pictures lie on their side, as the 3DS's screens do
constexpr int WIDTH = 320, HEIGHT = 240;
constexpr uint16_t WHITE = 0xFFFF, BLACK = 0, GREY = 0x8410, DIM = 0xAD55,
                   GREEN = 0x6F6E, ORANGE = 0xFD20, RED = 0xFACA;
constexpr int position(int x, int y) { return x * HEIGHT + (HEIGHT - 1 - y); }

// Letters from 3ds/gfx/font.png: white on black, 16 in a row, from the space on.
// The last one is the degree sign.
class Painter {
  public:
    static constexpr int CELL_WIDTH = 20, CELL_HEIGHT = 24, COLUMNS = 16,
                         COUNT = 96;

    Painter(uint16_t *target, const uint16_t *font)
        : target(target), font(font) {}

    void fill(int x, int y, int width, int height, uint16_t color) {
        for (int i = std::max(x, 0); i < std::min(x + width, WIDTH); i++) {
            for (int j = std::max(y, 0); j < std::min(y + height, HEIGHT);
                 j++) {
                target[position(i, j)] = color;
            }
        }
    }

    int width_of(const std::string &text) const {
        int width = 0;
        for (char c : text) {
            width += advance(cell(c));
        }
        return width;
    }

    // On black, cut off at the edges
    void write(int x, int y, const std::string &text, uint16_t color) {
        for (char c : text) {
            int which = cell(c);
            for (int i = std::max(-x, 0); i < CELL_WIDTH && x + i < WIDTH;
                 i++) {
                for (int j = 0; j < CELL_HEIGHT - 1 && y + j < HEIGHT; j++) {
                    unsigned strength = pixel(which, i, j) >> 5 & 0x3F;
                    if (strength > 0) {
                        target[position(x + i, y + j)] = shade(color, strength);
                    }
                }
            }
            x += advance(which);
        }
    }

  private:
    static int cell(char letter) {
        unsigned char c = letter;
        return c == 0xB0 ? COUNT - 1 : c >= ' ' && c < 0x7F ? c - ' ' : '?' - ' ';
    }
    uint16_t pixel(int which, int x, int y) const {
        return font[position(which % COLUMNS * CELL_WIDTH + x,
                             which / COLUMNS * CELL_HEIGHT + y)];
    }
    // The lowest row of a cell has a bar, which is as long as the letter is wide
    int advance(int which) const {
        int width = 0;
        while (width < CELL_WIDTH && pixel(which, width, CELL_HEIGHT - 1)) {
            width++;
        }
        return width;
    }
    static uint16_t shade(uint16_t color, unsigned strength) {
        unsigned r = (color >> 11) * strength / 63;
        unsigned g = (color >> 5 & 0x3F) * strength / 63;
        unsigned b = (color & 0x1F) * strength / 63;
        return r << 11 | g << 5 | b;
    }

    uint16_t *target;
    const uint16_t *font;
};

inline void paint(const View &view, uint16_t *target, const uint16_t *font) {
    Painter painter(target, font);
    painter.fill(0, 0, WIDTH, HEIGHT, BLACK);
    std::vector<std::string> notes;
    switch (view.state) {
    case View::ASKING:
        notes = {"Asking the PC..."};
        break;
    case View::SILENT:
        notes = {"The PC does not answer.", "Cemu 3DS Stream on the PC needs",
                 "to be version 3.4.0 or newer."};
        break;
    case View::REFUSED:
        notes = {"The PC does not know this 3DS.",
                 "Leave the game, and pair it again."};
        break;
    case View::OPEN:
        break;
    }
    int y = 2;
    for (const std::string &note : notes) {
        painter.write(10, y + 8, note, WHITE);
        y += 24;
    }
    if (view.state == View::OPEN) {
        for (const Line &line : view.answer.lines) {
            if (y > 100) {
                break;
            }
            painter.write(6, y, line.title, DIM);
            painter.write(74, y, line.text,
                          line.level == 2   ? RED
                          : line.level == 1 ? ORANGE
                                            : WHITE);
            y += 19;
        }
    }
    for (const Button &b : BUTTONS) {
        if (b.order != 0 && view.state != View::OPEN) {
            continue;
        }
        painter.fill(b.x, b.y, b.width, BUTTON_HEIGHT, GREY);
        painter.fill(b.x + 3, b.y + 3, b.width - 6, BUTTON_HEIGHT - 6, BLACK);
        std::string text = label(view, b.order);
        char value = current_value(view.answer, b.order);
        uint16_t color = WHITE;
        if (b.order != 0 && b.order == view.pending) {
            color = GREY;
        } else if (b.order == 'Z') {
            color = view.really_sleep ? ORANGE : WHITE;
        } else if (b.order != 0 && b.order != 'H') {
            color = value == '1' ? GREEN : value == '0' ? WHITE : GREY;
        }
        painter.write(b.x + (b.width - painter.width_of(text)) / 2,
                      b.y + (BUTTON_HEIGHT - 20) / 2, text, color);
    }
}

} // namespace pc_status
