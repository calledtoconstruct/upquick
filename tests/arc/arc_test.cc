#include "menu/arc.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

int g_failures = 0;

void fail(int line, const char *text)
{
    std::fprintf(stderr, "fail arc_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void expect(bool condition, const char *text, int line)
{
    if (!condition)
        fail(line, text);
}

double center_x(const ArcCard &card)
{
    return card.x + card.w / 2.0;
}

double center_y(const ArcCard &card)
{
    return card.y + card.h / 2.0;
}

double chord(const ArcCard &a, const ArcCard &b)
{
    const double dx = center_x(a) - center_x(b);
    const double dy = center_y(a) - center_y(b);
    return std::sqrt(dx * dx + dy * dy);
}

bool same_rect(const ArcCard &a, const ArcCard &b)
{
    return std::abs(a.x - b.x) < 0.01 && std::abs(a.y - b.y) < 0.01 && std::abs(a.w - b.w) < 0.01
        && std::abs(a.h - b.h) < 0.01;
}

bool contains(const ArcCard &card, double x, double y)
{
    return x >= card.x && y >= card.y && x < card.x + card.w && y < card.y + card.h;
}

void check_short_arc()
{
    const auto cards = place_background_arc(1920, 1080, 3, 1);
    expect(cards.size() == 3, "three pictures", __LINE__);
    expect(std::abs(center_x(cards[1]) - 960.0) < 0.01, "selected picture is centered", __LINE__);
    expect(std::abs(center_y(cards[1]) - 540.0) < 0.01, "selected picture is at mid height", __LINE__);
    expect(center_y(cards[0]) < 540.0, "the previous picture sits above", __LINE__);
    expect(center_y(cards[2]) > 540.0, "the next picture sits below", __LINE__);
    expect(center_x(cards[0]) < 960.0 && center_x(cards[2]) < 960.0, "neighbors sit left of center", __LINE__);
    expect(std::abs(chord(cards[0], cards[1]) - chord(cards[1], cards[2])) < 0.05, "the step is the same both ways",
           __LINE__);
    expect(cards[0].w < cards[1].w && cards[2].h < cards[1].h, "the center picture is larger", __LINE__);
    expect(cards[1].rank > cards[0].rank && cards[1].rank > cards[2].rank, "the center picture is on top", __LINE__);
    expect(!same_rect(cards[0], cards[2]), "a short list does not pile up", __LINE__);
    const double top = std::hypot(center_x(cards[0]), center_y(cards[0]));
    const double bottom = std::hypot(center_x(cards[2]), center_y(cards[2]) - 1080.0);
    expect(top > 200.0 && bottom > 200.0, "a short list stays off the corners", __LINE__);
}

void check_corner_stack()
{
    const auto cards = place_background_arc(1920, 1080, 12, 0);
    expect(cards.size() == 12, "twelve pictures", __LINE__);
    expect(std::abs(center_x(cards[0]) - 960.0) < 0.01 && std::abs(center_y(cards[0]) - 540.0) < 0.01,
           "the first picture stays centered", __LINE__);
    int piled = -1;
    for (int i = 1; i < 12; ++i) {
        if (same_rect(cards[static_cast<std::size_t>(i)], cards[static_cast<std::size_t>(i - 1)])) {
            piled = i - 1;
            break;
        }
    }
    expect(piled > 0 && piled < 8, "the arc reaches a corner before the list ends", __LINE__);
    if (piled < 0)
        return;
    double step = chord(cards[0], cards[1]);
    // The last move onto the corner is shorter. The steps before that match.
    for (int i = 1; i < piled - 1; ++i) {
        const double next = chord(cards[static_cast<std::size_t>(i)], cards[static_cast<std::size_t>(i + 1)]);
        expect(std::abs(next - step) < 0.05, "steps match until the corner", __LINE__);
    }
    for (int i = piled; i < 12; ++i)
        expect(same_rect(cards[static_cast<std::size_t>(i)], cards[static_cast<std::size_t>(piled)]),
               "corner pictures share one rectangle", __LINE__);
    expect(cards[static_cast<std::size_t>(piled)].rank > cards[11].rank, "the nearer corner picture is on top",
           __LINE__);
    const ArcCard &pile = cards[static_cast<std::size_t>(piled)];
    bool saw_top = false;
    for (int y = static_cast<int>(pile.y); y < static_cast<int>(pile.y + pile.h) && !saw_top; y += 8) {
        for (int x = static_cast<int>(pile.x); x < static_cast<int>(pile.x + pile.w); x += 8) {
            if (!contains(pile, x, y))
                continue;
            if (arc_card_at(cards, x, y) == piled)
                saw_top = true;
        }
    }
    expect(saw_top, "a corner click can hit the picture on top of the pile", __LINE__);
    const int buried = arc_card_at(cards, center_x(pile), center_y(pile));
    expect(buried >= 0 && cards[static_cast<std::size_t>(buried)].rank >= pile.rank,
           "a buried corner picture does not win the click", __LINE__);
}

void check_click()
{
    const auto cards = place_background_arc(1920, 1080, 3, 1);
    expect(arc_card_at(cards, 960, 540) == 1, "the center click hits the selected picture", __LINE__);
    expect(arc_card_at(cards, 1, 1) == -1, "empty space is not a picture", __LINE__);
    bool found = false;
    const ArcCard &side = cards[2];
    for (int y = static_cast<int>(side.y); y < static_cast<int>(side.y + side.h) && !found; y += 8) {
        for (int x = static_cast<int>(side.x); x < static_cast<int>(side.x + side.w); x += 8) {
            if (contains(side, x, y) && !contains(cards[1], x, y)) {
                expect(arc_card_at(cards, x, y) == 2, "a visible side picture can be clicked", __LINE__);
                found = true;
                break;
            }
        }
    }
    expect(found, "a side picture is not completely covered", __LINE__);
}

void check_edges()
{
    expect(place_background_arc(0, 1080, 3, 0).empty(), "no screen", __LINE__);
    expect(place_background_arc(1920, 1080, 0, 0).empty(), "no pictures", __LINE__);
    const auto cards = place_background_arc(1280, 800, 2, 9);
    expect(cards.size() == 2, "two pictures", __LINE__);
    expect(std::abs(center_x(cards[1]) - 640.0) < 0.01, "the last picture is centered when it is selected", __LINE__);
    expect(center_y(cards[0]) < 400.0, "the other picture stays on the arc above", __LINE__);
}

} // namespace

int main()
{
    check_short_arc();
    check_corner_stack();
    check_click();
    check_edges();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: arc_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: arc_test ok\n");
    return 0;
}
