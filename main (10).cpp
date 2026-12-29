#define TESLA_INIT_IMPL
#include <exception_wrap.hpp>
#include <tesla.hpp>

#include <algorithm>
#include <cstdio>
#include <sys/stat.h>

namespace {

constexpr const char *kPath = "sdmc:/config/bt-balance/balance.txt";
constexpr const char *kSeen = "sdmc:/config/bt-balance/audio_seen.txt";

int ReadBalance() {
    int value = 0;
    if (FILE *f = std::fopen(kPath, "r")) {
        if (std::fscanf(f, "%d", &value) != 1)
            value = 0;
        std::fclose(f);
    }
    return std::clamp(value, -100, 100);
}

void WriteBalance(int value) {
    mkdir("sdmc:/config/bt-balance", 0777);
    if (FILE *f = std::fopen(kPath, "w")) {
        std::fprintf(f, "%d\n", value);
        std::fclose(f);
    }
}

}  // namespace

class GuiMain : public tsl::Gui {
  public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("BT Balance", "0.1.0");
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CategoryHeader("Left (-)  /  Right (+)"));
        auto* bar = new tsl::elm::TrackBar(" ", false, false, true, "Balance", "%");
        bar->setRange(-100, 100);
        bar->setProgress(static_cast<u16>(ReadBalance() + 100));
        bar->setValueChangedListener([](u16 offset) {
            WriteBalance(static_cast<int>(offset) - 100);
        });
        list->addItem(bar);

        auto* centre = new tsl::elm::ListItem("Centre");
        centre->setClickListener([bar](u64 keys) {
            if (!(keys & HidNpadButton_A))
                return false;
            WriteBalance(0);
            bar->setProgress(100);
            return true;
        });
        list->addItem(centre);

        struct stat st;
        list->addItem(new tsl::elm::ListItem("Bluetooth audio hooked",
                                             stat(kSeen, &st) == 0 ? "Seen" : "Not yet"));

        frame->setContent(list);
        return frame;
    }
};

class BalanceOverlay : public tsl::Overlay {
  public:
    std::unique_ptr<tsl::Gui> loadInitialGui() override {
        return initially<GuiMain>();
    }
};

int main(int argc, char** argv) {
    return tsl::loop<BalanceOverlay>(argc, argv);
}
