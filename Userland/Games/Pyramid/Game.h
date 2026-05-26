/*
 * Copyright (c) 2026, the SerenityOS developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/Vector.h>
#include <LibCards/CardGame.h>
#include <LibCards/CardStack.h>

using Cards::Card;
using Cards::CardStack;

namespace Pyramid {

enum class GameOverReason {
    Victory,
    NewGame,
    Quit,
};

class Game final : public Cards::CardGame {
    C_OBJECT_ABSTRACT(Game)
public:
    static constexpr int width = 700;
    static constexpr int height = 500;

    static ErrorOr<NonnullRefPtr<Game>> try_create();
    virtual ~Game() override = default;

    void setup();

    Function<void(u32)> on_score_update;
    Function<void(u32)> on_streak_update;
    Function<void()> on_game_start;
    Function<void(GameOverReason, u32)> on_game_end;
    Function<void(bool)> on_undo_availability_change;
    Function<void(bool)> on_redeal_availability_change;

    void perform_undo();
    void redeal();
    bool can_redeal() const;

private:
    Game();

    struct LastMove {
        enum class Type {
            Invalid,
            PyramidRemove,
            StockDraw,
            WasteRemove,
        };
        Type type { Type::Invalid };
        u32 pyramid_index { 0 };
        u32 pyramid_row { 0 };
        u32 pyramid_col { 0 };
        u32 second_pyramid_index { 0 };
        u32 second_pyramid_row { 0 };
        u32 second_pyramid_col { 0 };
        bool has_second_pyramid { false };
        Vector<u32> flipped_indices;
        u32 score_before { 0 };
        u32 streak_before { 0 };
        bool waste_removed { false };
    };

    static constexpr size_t pyramid_rows = 7u;
    static constexpr size_t pyramid_cards = 28u;
    static constexpr size_t cards_per_row(size_t row) { return row + 1u; }

    enum StackLocation {
        Stock,
        Waste,
        Discard,
        PyramidFirst,
        PyramidLast = PyramidFirst + pyramid_cards - 1,
        __Count
    };

    static size_t pyramid_index(size_t row, size_t col)
    {
        return row * (row + 1u) / 2u + col;
    }

    static Gfx::IntPoint card_position_for_location(size_t row, size_t col);
    void update_card_status(size_t row, size_t col);
    void remove_pyramid_card(size_t row, size_t col);
    void remove_waste_card();
    void flip_uncovered_cards(size_t row, size_t col, Vector<u32>& flipped_indices);
    bool has_valid_moves() const;
    void draw_from_stock();
    void update_score(u32 delta);
    void update_streak();
    void check_for_victory();
    void check_for_game_over();
    void start_timer_if_necessary();
    void clear_selection();

    virtual void paint_event(GUI::PaintEvent&) override;
    virtual void mousedown_event(GUI::MouseEvent&) override;
    virtual void mouseup_event(GUI::MouseEvent&) override;
    virtual void mousemove_event(GUI::MouseEvent&) override;
    virtual void keydown_event(GUI::KeyEvent&) override;

    u32 m_score { 0 };
    u32 m_streak { 0 };
    u8 m_redeals_left { 2 };
    LastMove m_last_move;

    RefPtr<Card> m_selected_card;
    u32 m_selected_pyramid_index { 0 };
    bool m_selected_is_waste { false };

    enum class State {
        WaitingForNewGame,
        GameInProgress,
        GameOver,
    };
    State m_state { State::WaitingForNewGame };
};

}
