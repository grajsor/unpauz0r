#include "ui/card.h"

#include "ui/controls.h"
#include "ui/modal.h"
#include "ui/paint.h"

#include <commctrl.h>

#include <algorithm>

namespace gz {
namespace {

// At 96 DPI.
constexpr int kWidth = 560;
constexpr int kMargin = 16;
constexpr int kButtonHeight = 27;
constexpr int kLeastButton = 76;
constexpr int kPicture = 48;
constexpr int kPictureWidth = 80;
constexpr int kPictureHeight = 78;

constexpr int kHeading = 0xFFFD;
constexpr int kText = 0xFFFE;

class CardWindow : public Modal {
public:
    explicit CardWindow(const Card& card) : card_(card), answer_(card.cancelId) {}

    int show(HWND owner, std::optional<int> left) {
        run(owner, card_.heading, {left, card_.byItself});
        return answer_;
    }

private:
    void build() override {
        styleText(add(WC_STATICW, card_.heading, SS_NOPREFIX | SS_EDITCONTROL, kHeading), FontRole::Body,
                  Color::Bright, Color::Panel);
        styleText(add(WC_STATICW, card_.text, SS_NOPREFIX | SS_EDITCONTROL, kText), FontRole::Body,
                  Color::Fg, Color::Panel);
        for (const CardPicture& picture : card_.pictures) {
            stylePicture(add(WC_BUTTONW, picture.text, WS_TABSTOP | BS_PUSHBUTTON, picture.id), picture.icon,
                         kPicture, Color::Panel);
        }
        for (const CardButton& button : card_.buttons) {
            const bool isDefault = button.id == card_.defaultId;
            styleButton(add(WC_BUTTONW, button.text,
                            WS_TABSTOP | (isDefault ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), button.id),
                        ButtonKind::Normal, Color::Panel);
        }
    }

    SIZE arrange(UINT dpi) override {
        const auto px = [dpi](int size) { return Theme::px(size, dpi); };
        const HFONT font = theme().font(FontRole::Body, dpi);
        const int margin = px(kMargin);
        const int width = px(kWidth);
        const int inside = width - 2 * margin;
        int y = px(12);
        const int heading = textHeight(card_.heading, font, inside);
        place(kHeading, margin, y, inside, heading);
        y += heading + px(4);
        const int text = textHeight(card_.text, font, inside);
        place(kText, margin, y, inside, text);
        y += text + px(14);
        const int across = (inside + px(8)) / (px(kPictureWidth) + px(8));
        for (size_t i = 0; i < card_.pictures.size(); ++i) {
            const int column = static_cast<int>(i) % across;
            const int row = static_cast<int>(i) / across;
            place(card_.pictures[i].id, margin + column * px(kPictureWidth + 8),
                  y + row * px(kPictureHeight + 8), px(kPictureWidth), px(kPictureHeight));
        }
        if (!card_.pictures.empty()) {
            const int rows = (static_cast<int>(card_.pictures.size()) + across - 1) / across;
            y += rows * px(kPictureHeight + 8) + px(6);
        }
        int right = width - margin;
        for (auto button = card_.buttons.rbegin(); button != card_.buttons.rend(); ++button) {
            const int wide = std::max(px(kLeastButton),
                                      static_cast<int>(textSize(button->text, font).cx) + px(26));
            place(button->id, right - wide, y, wide, px(kButtonHeight));
            right -= wide + px(8);
        }
        return {width, y + px(kButtonHeight + 14)};
    }

    void command(int id, int code) override {
        const auto hasId = [id](const auto& one) { return one.id == id; };
        const bool isButton = std::ranges::any_of(card_.buttons, hasId);
        if (id == IDCANCEL && !isButton) {
            cancel();
        } else if (code == BN_CLICKED &&
                   (isButton || std::ranges::any_of(card_.pictures, hasId))) {
            answer_ = id;
            close();
        }
    }

    void cancel() override {
        answer_ = card_.cancelId;
        close();
    }

    int defaultButton() const override { return card_.defaultId; }
    HWND first() const override { return item(card_.defaultId); }

    const Card& card_;
    int answer_;
};

}  // namespace

int showCard(HWND owner, const Card& card, std::optional<int> left) {
    return CardWindow(card).show(owner, left);
}

void cardsThemeChanged() { modalsThemeChanged(); }

void closeCard(HWND owner) { closeModals(owner); }

}  // namespace gz
