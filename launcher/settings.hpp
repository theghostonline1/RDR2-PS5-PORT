// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 theghostonline
//
// The settings the launcher shows, and settings.ini itself. The payload reads that file
// (src/rdr2-60fps.c); here only the lines that change are touched, so what you added by hand stays.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace port {

struct Choice {
  const char *value, *label;
};

struct Setting {
  const char *key, *label, *help;
  std::vector<Choice> choices;
  int usual;  // the payload's own value when the file has none
};

inline const std::vector<Setting>& display_settings() {
  static const std::vector<Setting> all = {
      {"fps", "Frame Rate",
       "30 is the quality mode: the best picture at a steady pace. No limit is the same picture as fast as the console "
       "can draw it, about 40 fps, which is quicker to react but less even. 60 is the performance mode: smoothest, and "
       "heavy places like Saint Denis can drop below it.",
       {{"30", "30 fps"}, {"0", "No limit"}, {"60", "60 fps"}}, 0},
      {"graphics", "Graphics",
       "Uses the PC version's own settings, which are still in the PS4 game. Automatic is Quality at "
       "60 fps and Ultra otherwise. Ultra sets everything to its highest: shadows, reflections, light shafts, water, grass, trees "
       "and how far away things keep their detail. Quality is lighter, and holds 60 fps.",
       {{"auto", "Automatic"}, {"stock", "Original"}, {"quality", "Quality"}, {"ultra", "Ultra"}}, 0},
      {"native4k", "Full 4K",
       "Draws the whole 3840x2160 picture. The PS4 Pro only draws half of it, in a checkerboard, and fills in the "
       "rest. It looks best with 30 fps. With Always, 60 fps won't hold.",
       {{"1", "Except at 60 fps"}, {"2", "Always"}, {"0", "Off"}}, 0},
      {"checkerboard", "4K Output",
       "Lets the game draw its 4K picture on a 1080p TV too, which makes it much sharper there. A 4K TV always "
       "gets it.",
       {{"1", "Always"}, {"0", "4K TVs only"}}, 0},
      {"render_scale", "Render Resolution",
       "How large a picture the game draws before it is scaled to 4K. Lower it when 60 fps isn't steady.",
       {{"0", "Full, 2160p"}, {"5", "5/6, 1800p"}, {"3", "3/4, 1620p"}, {"2", "2/3, 1440p"}, {"1", "1/2, 1080p"}},
       0},
      {"stats", "Numbers on Screen",
       "In a corner while you play. Performance shows the frame rate, how slow the slowest 1% is, the console's heat, "
       "clocks, fan and power, and the memory the picture uses. Also in the game's menu, under Look of the game.",
       {{"0", "Off"}, {"1", "Frame rate"}, {"2", "Frame rate and place"}, {"3", "Performance"}}, 0},
      {"mods", "Mods",
       "Uses the lighting, weather and texture files in /data/rdr2-ps5-port/mods instead of the game's own. The game "
       "isn't changed, so turning this off brings its own files back.",
       {{"1", "On"}, {"0", "Off"}}, 0},
      {"tiles", "Home Screen Tiles",
       "Which RDR2 tiles you see when you aren't playing. The PS5 tile starts the game with your settings from here. "
       "The PS4 tile is there while you play, to go back to the game. With Game only, hold Triangle while the game "
       "opens to get to these pages. Choose All three before you remove this app.",
       {{"0", "All three"}, {"1", "Game and launcher"}, {"2", "Game only"}}, 0},
      {"mem8gb", "Memory (experimental)",
       "8 GiB of memory for the game, a PS4 game gets 5.25. Load ps-patch-system before you press Play. Worked on "
       "firmware 14.23, not tried on others yet: it can freeze your console. For 5.50 to 13.60, 14.23 and 14.42.",
       {{"0", "Off"}, {"1", "8 GiB, experimental"}}, 0},
  };
  return all;
}

inline const std::vector<Setting>& controller_settings() {
  static const std::vector<Setting> all = {
      {"triggers", "Trigger Effects",
       "How strongly L2 and R2 push back. Each weapon has its own pull and kick, a bow gets heavier as you draw it, "
       "and an empty gun goes slack.",
       {{"100", "100%"}, {"80", "80%"}, {"60", "60%"}, {"40", "40%"}, {"20", "20%"}, {"0", "Off"}}, 0},
      {"light_bar", "Light Bar", "Shows your health, amber in Dead Eye, and red and blue when the law is after you.",
       {{"1", "On"}, {"0", "Off"}}, 0},
      {"dualsense_buttons", "DualSense Buttons",
       "The game's hints show a DualSense's Options button and touchpad, and its texts call it by its name.",
       {{"1", "On"}, {"0", "Off"}}, 0},
  };
  return all;
}

inline const std::vector<Setting>& trainer_settings() {
  static const std::vector<Setting> all = {
      {"menu", "Trainer Menu",
       "Options for you, your horse, weapons, travel and the world, in story mode. In the game, hold R3 and press Right "
       "on the D-pad. When it's off, the menu doesn't open and none of its options run, not even the ones you kept for "
       "next time. Those are back when you turn it on again.",
       {{"1", "On"}, {"0", "Off"}}, 0},
  };
  return all;
}

class Ini {
 public:
  std::string text;

  // The last line that sets it counts, as in the payload; empty when none does.
  std::string get(std::string_view key) const {
    std::string found;
    for (size_t at = 0; at < text.size();) {
      const size_t end = line_end(at);
      if (sets(at, end, key)) {
        found = text.substr(at + key.size() + 1, end - at - key.size() - 1);
        while (!found.empty() && (found.back() == '\r' || found.back() == ' ')) found.pop_back();
      }
      at = end + 1;
    }
    return found;
  }

  void set(std::string_view key, std::string_view value) {
    const std::string line = std::string(key) + "=" + std::string(value);
    bool done = false;
    for (size_t at = 0; at < text.size();) {
      size_t end = line_end(at);
      if (sets(at, end, key)) {
        if (done) {  // set twice: one is enough
          text.erase(at, end + 1 - at);
          continue;
        }
        text.replace(at, end - at, line);
        end = at + line.size(), done = true;
      }
      at = end + 1;
    }
    if (done) return;
    if (!text.empty() && text.back() != '\n') text += '\n';
    text += line + "\n";
  }

 private:
  size_t line_end(size_t at) const { return std::min(text.find('\n', at), text.size()); }
  bool sets(size_t at, size_t end, std::string_view key) const {
    return end - at > key.size() && text.compare(at, key.size(), key) == 0 && text[at + key.size()] == '=';
  }
};

// Which choice the file makes; the usual one when it makes none we know.
inline int chosen(const Ini& ini, const Setting& s) {
  const std::string v = ini.get(s.key);
  for (size_t i = 0; i < s.choices.size(); i++)
    if (v == s.choices[i].value) return int(i);
  return s.usual;
}

}  // namespace port
