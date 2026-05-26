/*
 * Copyright (c) 2026, the SerenityOS developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "Game.h"
#include <AK/Random.h>
#include <LibCards/CardPainter.h>
#include <LibGUI/Application.h>
#include <LibGUI/Painter.h>
#include <LibGfx/Palette.h>

namespace Pyramid {

static constexpr int s_pyramid_top_y = 5;
static constexpr int s_stock_x = 10;
static constexpr int s_stock_y = 5;
static constexpr int s_waste_x = 10 + Card::width + 10;
static constexpr int s_waste_y = 5;
static constexpr int s_discard_x = Game::width - Card::width - 10;
static constexpr int s_discard_y = 5;

Game::Game() = default;

ErrorOr<NonnullRefPtr<Game>> Game::try_create()
{
    auto game = TRY(adopt_nonnull_ref_or_enomem(new (nothrow) Game()));

    TRY(game->add_stack(Gfx::IntPoint { s_stock_x, s_stock_y }, CardStack::Type::Stock));
    TRY(game->add_stack(Gfx::IntPoint { s_waste_x, s_waste_y }, CardStack::Type::Waste));
    TRY(game->add_stack(Gfx::IntPoint { s_discard_x, s_discard_y }, CardStack::Type::Waste));

    for (size_t row = 0; row < pyramid_rows; ++row) {
        for (size_t col = 0; col < cards_per_row(row); ++col) {
            auto position = card_position_for_location(row, col);
            TRY(game->add_stack(position, CardStack::Type::Normal));
        }
    }

    return game;
}

void Game::setup()
{
    if (on_game_end)
        on_game_end(GameOverReason::NewGame, m_score);

    for (auto& stack : stacks())
        stack->clear();

    m_score = 0;
    m_streak = 0;
    m_redeals_left = 2;
    m_last_move = {};
    m_selected_card.clear();
    m_selected_is_waste = false;

    if (on_undo_availability_change)
        on_undo_availability_change(false);
    if (on_score_update)
        on_score_update(0);
    if (on_streak_update)
        on_streak_update(0);

    auto deck = Cards::create_standard_deck(Cards::Shuffle::Yes).release_value_but_fixme_should_propagate_errors();

    for (size_t row = 0; row < pyramid_rows; ++row) {
        for (size_t col = 0; col < cards_per_row(row); ++col) {
            auto& stack = stack_at_location(PyramidFirst + pyramid_index(row, col));
            auto card = deck.take_last();
            card->set_upside_down(false);
            card->set_disabled(false);
            stack.push(card).release_value_but_fixme_should_propagate_errors();
        }
    }

    auto& stock = stack_at_location(Stock);

    while (!deck.is_empty())
        stock.push(deck.take_last()).release_value_but_fixme_should_propagate_errors();

    auto first_waste = stock.pop();
    first_waste->set_upside_down(false);
    auto& waste = stack_at_location(Waste);
    waste.push(first_waste).release_value_but_fixme_should_propagate_errors();

    for (size_t row = 0; row < pyramid_rows; ++row) {
        for (size_t col = 0; col < cards_per_row(row); ++col)
            update_card_status(row, col);
    }

    m_state = State::WaitingForNewGame;
    if (on_redeal_availability_change)
        on_redeal_availability_change(false);
    update();
}

Gfx::IntPoint Game::card_position_for_location(size_t row, size_t col)
{
    int pyramid_start_x = (width / 2) - static_cast<int>((row + 1) * Card::width) / 2;
    int x = pyramid_start_x + static_cast<int>(col) * Card::width;
    int y = s_pyramid_top_y + static_cast<int>(row) * (Card::height / 2);
    return { x, y };
}

void Game::update_card_status(size_t row, size_t col)
{
    if (row == pyramid_rows - 1)
        return;

    size_t idx = pyramid_index(row, col);

    bool covered = false;

    auto const& left_coverer_idx = pyramid_index(row + 1, col);
    if (!stack_at_location(PyramidFirst + left_coverer_idx).is_empty())
        covered = true;

    if (!covered) {
        auto const& right_coverer_idx = pyramid_index(row + 1, col + 1);
        if (!stack_at_location(PyramidFirst + right_coverer_idx).is_empty())
            covered = true;
    }

    auto& stack = stack_at_location(PyramidFirst + idx);
    if (!stack.is_empty())
        stack.peek().set_disabled(covered);
}

static int card_value(Card const& card)
{
    return static_cast<int>(to_underlying(card.rank())) + 1;
}

void Game::clear_selection()
{
    if (m_selected_card) {
        m_selected_card->set_inverted(false);
        if (!m_selected_is_waste) {
            auto& stack = stack_at_location(PyramidFirst + m_selected_pyramid_index);
            update(stack.bounding_box());
        } else {
            update(stack_at_location(Waste).bounding_box());
        }
    }
    m_selected_card.clear();
    m_selected_is_waste = false;
}

void Game::remove_pyramid_card(size_t row, size_t col)
{
    auto& stack = stack_at_location(PyramidFirst + pyramid_index(row, col));
    if (stack.is_empty())
        return;

    auto card = stack.pop();
    stack_at_location(Discard).push(card).release_value_but_fixme_should_propagate_errors();

    update(stack.bounding_box());
    update(stack_at_location(Discard).bounding_box());

    update_streak();
    update_score(25 + m_streak * 5);

    Vector<u32> flipped_indices;
    flip_uncovered_cards(row, col, flipped_indices);

    start_timer_if_necessary();
    check_for_victory();

    m_last_move.type = LastMove::Type::PyramidRemove;
    m_last_move.pyramid_index = pyramid_index(row, col);
    m_last_move.pyramid_row = row;
    m_last_move.pyramid_col = col;
    m_last_move.has_second_pyramid = false;
    m_last_move.flipped_indices = move(flipped_indices);
    m_last_move.score_before = m_score - (25 + m_streak * 5);
    m_last_move.streak_before = m_streak - 1;
    m_last_move.waste_removed = false;
    if (on_undo_availability_change)
        on_undo_availability_change(true);
}

void Game::remove_waste_card()
{
    auto& waste = stack_at_location(Waste);
    if (waste.is_empty())
        return;

    auto card = waste.pop();
    stack_at_location(Discard).push(card).release_value_but_fixme_should_propagate_errors();

    update(waste.bounding_box());
    update(stack_at_location(Discard).bounding_box());
}

void Game::flip_uncovered_cards(size_t removed_row, size_t removed_col, Vector<u32>& flipped_indices)
{
    if (removed_row == 0)
        return;

    auto above_row = removed_row - 1;

    for (int dc = -1; dc <= 0; ++dc) {
        int above_col = static_cast<int>(removed_col) + dc;
        if (above_col < 0 || static_cast<size_t>(above_col) >= cards_per_row(above_row))
            continue;

        auto above_idx = pyramid_index(above_row, static_cast<size_t>(above_col));
        auto& stack = stack_at_location(PyramidFirst + above_idx);
        if (stack.is_empty() || !stack.peek().is_disabled())
            continue;

        bool still_covered = false;

        size_t coverer_col1 = static_cast<size_t>(above_col);
        if (static_cast<int>(coverer_col1) != static_cast<int>(removed_col)) {
            auto coverer_idx1 = pyramid_index(removed_row, coverer_col1);
            if (!stack_at_location(PyramidFirst + coverer_idx1).is_empty())
                still_covered = true;
        }

        if (!still_covered) {
            size_t coverer_col2 = static_cast<size_t>(above_col + 1);
            if (static_cast<int>(coverer_col2) != static_cast<int>(removed_col)) {
                auto coverer_idx2 = pyramid_index(removed_row, coverer_col2);
                if (!stack_at_location(PyramidFirst + coverer_idx2).is_empty())
                    still_covered = true;
            }
        }

        if (!still_covered) {
            stack.peek().set_disabled(false);
            update(stack.bounding_box());
            flipped_indices.append(above_idx);
        }
    }
}

void Game::draw_from_stock()
{
    auto& stock = stack_at_location(Stock);
    auto& waste = stack_at_location(Waste);

    if (stock.is_empty())
        return;

    clear_selection();

    auto old_stock_rect = stock.bounding_box();

    auto card = stock.pop();
    card->set_upside_down(false);
    waste.push(card).release_value_but_fixme_should_propagate_errors();

    update(old_stock_rect);
    update(stock.bounding_box());
    update(waste.bounding_box());

    m_streak = 0;
    if (on_streak_update)
        on_streak_update(m_streak);

    start_timer_if_necessary();

    m_last_move.type = LastMove::Type::StockDraw;
    m_last_move.score_before = m_score;
    m_last_move.streak_before = m_streak;
    if (on_undo_availability_change)
        on_undo_availability_change(true);

    if (stock.is_empty()) {
        if (on_redeal_availability_change)
            on_redeal_availability_change(can_redeal());
        if (!has_valid_moves())
            check_for_game_over();
    }
}

bool Game::can_redeal() const
{
    if (m_redeals_left == 0)
        return false;

    auto const& stock = stacks()[Stock];
    auto const& waste = stacks()[Waste];

    return stock->is_empty() && !waste->is_empty();
}

void Game::redeal()
{
    if (!can_redeal())
        return;

    clear_selection();

    auto& stock = stack_at_location(Stock);
    auto& waste = stack_at_location(Waste);

    Vector<NonnullRefPtr<Card>> cards;
    while (!waste.is_empty()) {
        auto card = waste.pop();
        card->set_upside_down(true);
        cards.prepend(card);
    }

    for (auto& card : cards)
        stock.push(card).release_value_but_fixme_should_propagate_errors();

    m_redeals_left--;
    if (on_redeal_availability_change)
        on_redeal_availability_change(can_redeal());

    update(stock.bounding_box());
    update(waste.bounding_box());

    if (m_state == State::WaitingForNewGame)
        start_timer_if_necessary();

    m_last_move = {};
    if (on_undo_availability_change)
        on_undo_availability_change(false);
}

bool Game::has_valid_moves() const
{
    if (can_redeal())
        return true;

    auto const& waste = stacks()[Waste];

    for (size_t row1 = 0; row1 < pyramid_rows; ++row1) {
        for (size_t col1 = 0; col1 < cards_per_row(row1); ++col1) {
            auto const& stack1 = stacks()[PyramidFirst + pyramid_index(row1, col1)];
            if (stack1->is_empty())
                continue;
            auto const& card1 = stack1->peek();
            if (card1.is_disabled())
                continue;
            int val1 = card_value(card1);

            if (val1 == 13)
                return true;

            for (size_t row2 = row1; row2 < pyramid_rows; ++row2) {
                size_t start_col = (row2 == row1) ? col1 + 1 : 0;
                for (size_t col2 = start_col; col2 < cards_per_row(row2); ++col2) {
                    auto const& stack2 = stacks()[PyramidFirst + pyramid_index(row2, col2)];
                    if (stack2->is_empty())
                        continue;
                    auto const& card2 = stack2->peek();
                    if (card2.is_disabled())
                        continue;
                    if (val1 + card_value(card2) == 13)
                        return true;
                }
            }

            if (!waste->is_empty() && val1 + card_value(waste->peek()) == 13)
                return true;
        }
    }

    if (!waste->is_empty() && card_value(waste->peek()) == 13)
        return true;

    return !stacks()[Stock]->is_empty();
}

void Game::update_score(u32 delta)
{
    m_score += delta;
    if (on_score_update)
        on_score_update(m_score);
}

void Game::update_streak()
{
    ++m_streak;
    if (on_streak_update)
        on_streak_update(m_streak);
}

void Game::check_for_victory()
{
    for (size_t row = 0; row < pyramid_rows; ++row) {
        for (size_t col = 0; col < cards_per_row(row); ++col) {
            if (!stack_at_location(PyramidFirst + pyramid_index(row, col)).is_empty())
                return;
        }
    }

    update_score(100);
    m_state = State::GameOver;
    if (on_game_end)
        on_game_end(GameOverReason::Victory, m_score);
}

void Game::check_for_game_over()
{
    m_state = State::GameOver;
    if (on_game_end)
        on_game_end(GameOverReason::NewGame, m_score);
}

void Game::perform_undo()
{
    if (m_last_move.type == LastMove::Type::Invalid)
        return;

    if (m_state == State::GameOver)
        return;

    clear_selection();

    if (m_last_move.type == LastMove::Type::StockDraw) {
        auto& stock = stack_at_location(Stock);
        auto& waste = stack_at_location(Waste);

        auto card = waste.pop();
        card->set_upside_down(true);
        stock.push(card).release_value_but_fixme_should_propagate_errors();

        update(stock.bounding_box());
        update(waste.bounding_box());
        update();
    }

    if (m_last_move.type == LastMove::Type::WasteRemove) {
        auto& waste = stack_at_location(Waste);
        auto& discard = stack_at_location(Discard);

        auto card = discard.pop();
        card->set_upside_down(false);
        waste.push(card).release_value_but_fixme_should_propagate_errors();

        update(waste.bounding_box());
        update(discard.bounding_box());
        update();
    }

    if (m_last_move.type == LastMove::Type::PyramidRemove) {
        auto& discard = stack_at_location(Discard);

        if (m_last_move.has_second_pyramid) {
            auto& stack = stack_at_location(PyramidFirst + m_last_move.pyramid_index);
            auto card = discard.pop();
            card->set_upside_down(false);
            card->set_disabled(false);
            stack.push(card).release_value_but_fixme_should_propagate_errors();
            update(stack.bounding_box());
        }

        u32 first_index = m_last_move.has_second_pyramid ? m_last_move.second_pyramid_index : m_last_move.pyramid_index;
        auto& stack = stack_at_location(PyramidFirst + first_index);
        auto card = discard.pop();
        card->set_upside_down(false);
        card->set_disabled(false);
        stack.push(card).release_value_but_fixme_should_propagate_errors();
        update(stack.bounding_box());

        if (m_last_move.waste_removed) {
            auto waste_card = discard.pop();
            auto& waste = stack_at_location(Waste);
            waste.push(waste_card).release_value_but_fixme_should_propagate_errors();
            update(waste.bounding_box());
        }

        for (auto flipped_idx : m_last_move.flipped_indices) {
            auto& flipped_stack = stack_at_location(PyramidFirst + flipped_idx);
            if (!flipped_stack.is_empty()) {
                flipped_stack.peek().set_disabled(true);
                update(flipped_stack.bounding_box());
            }
        }

        update(discard.bounding_box());
        update();
    }

    m_score = m_last_move.score_before;
    m_streak = m_last_move.streak_before;
    if (on_score_update)
        on_score_update(m_score);
    if (on_streak_update)
        on_streak_update(m_streak);

    m_last_move = {};
    if (on_undo_availability_change)
        on_undo_availability_change(false);
}

void Game::paint_event(GUI::PaintEvent& event)
{
    GUI::Frame::paint_event(event);

    GUI::Painter painter(*this);
    painter.add_clip_rect(frame_inner_rect());
    painter.add_clip_rect(event.rect());

    auto bg_color = background_color();
    for (auto& stack : stacks()) {
        if (stack->is_empty() && stack->type() == CardStack::Type::Stock && !can_redeal())
            continue;
        if (stack->is_empty() && stack->type() == CardStack::Type::Normal)
            continue;
        stack->paint(painter, bg_color);
    }
}

void Game::mousedown_event(GUI::MouseEvent& event)
{
    GUI::Frame::mousedown_event(event);

    if (m_state == State::GameOver) {
        setup();
        return;
    }

    auto click_location = event.position();

    auto& stock = stack_at_location(Stock);
    if (stock.bounding_box().contains(click_location)) {
        if (stock.is_empty() && can_redeal()) {
            redeal();
            return;
        }
        draw_from_stock();
        return;
    }

    auto& waste = stack_at_location(Waste);

    if (waste.bounding_box().contains(click_location) && !waste.is_empty()) {
        int waste_val = card_value(waste.peek());

        if (!m_selected_card) {
            if (waste_val == 13) {
                remove_waste_card();

                m_last_move.type = LastMove::Type::WasteRemove;
                m_last_move.score_before = m_score;
                m_last_move.streak_before = m_streak;
                if (on_undo_availability_change)
                    on_undo_availability_change(true);

                if (waste.is_empty() && has_valid_moves())
                    start_timer_if_necessary();
                if (!has_valid_moves())
                    check_for_game_over();
                return;
            }

            m_selected_card = waste.peek();
            m_selected_is_waste = true;
            m_selected_card->set_inverted(true);
            update(waste.bounding_box());
            return;
        }

        if (m_selected_is_waste) {
            clear_selection();
            return;
        }

        auto& selected_card = *m_selected_card;
        int selected_val = card_value(selected_card);

        if (selected_val + waste_val == 13 || selected_val == 13) {
            remove_waste_card();

            size_t pyramid_idx = m_selected_pyramid_index;
            size_t row = 0, col = 0;
            for (size_t r = 0; r < pyramid_rows; ++r) {
                size_t cards = cards_per_row(r);
                if (pyramid_idx < cards) {
                    row = r;
                    col = pyramid_idx;
                    break;
                }
                pyramid_idx -= cards;
            }

            clear_selection();
            remove_pyramid_card(row, col);
            m_last_move.waste_removed = true;

            if (m_state == State::GameInProgress && !has_valid_moves())
                check_for_game_over();
        } else {
            clear_selection();
        }
        return;
    }

    for (ssize_t i = PyramidLast; i >= PyramidFirst; --i) {
        auto& stack = stack_at_location(i);
        if (stack.is_empty())
            continue;

        auto& card = stack.peek();
        if (card.is_disabled())
            continue;

        if (!card.rect().contains(click_location))
            continue;

        int card_val = card_value(card);

        if (card_val == 13) {
            clear_selection();

            size_t pyramid_idx = i - PyramidFirst;
            size_t row = 0, col = 0;
            for (size_t r = 0; r < pyramid_rows; ++r) {
                size_t cards = cards_per_row(r);
                if (pyramid_idx < cards) {
                    row = r;
                    col = pyramid_idx;
                    break;
                }
                pyramid_idx -= cards;
            }
            remove_pyramid_card(row, col);
            return;
        }

        if (!m_selected_card) {
            m_selected_card = card;
            m_selected_pyramid_index = i - PyramidFirst;
            m_selected_is_waste = false;
            m_selected_card->set_inverted(true);
            update(card.rect());
            return;
        }

        if (!m_selected_is_waste) {
            auto& selected_card = *m_selected_card;
            int selected_val = card_value(selected_card);

            if (selected_val + card_val == 13) {
                size_t selected_idx = m_selected_pyramid_index;
                size_t sel_row = 0, sel_col = 0;
                for (size_t r = 0; r < pyramid_rows; ++r) {
                    size_t cards = cards_per_row(r);
                    if (selected_idx < cards) {
                        sel_row = r;
                        sel_col = selected_idx;
                        break;
                    }
                    selected_idx -= cards;
                }

                size_t pyramid_idx2 = i - PyramidFirst;
                size_t row2 = 0, col2 = 0;
                for (size_t r = 0; r < pyramid_rows; ++r) {
                    size_t cards = cards_per_row(r);
                    if (pyramid_idx2 < cards) {
                        row2 = r;
                        col2 = pyramid_idx2;
                        break;
                    }
                    pyramid_idx2 -= cards;
                }

                clear_selection();

                remove_pyramid_card(sel_row, sel_col);
                auto first_pyramid_index = m_last_move.pyramid_index;
                auto first_pyramid_row = m_last_move.pyramid_row;
                auto first_pyramid_col = m_last_move.pyramid_col;
                auto first_flipped = move(m_last_move.flipped_indices);
                auto first_score_before = m_last_move.score_before;
                auto first_streak_before = m_last_move.streak_before;

                remove_pyramid_card(row2, col2);
                for (auto idx : first_flipped)
                    m_last_move.flipped_indices.append(idx);
                m_last_move.has_second_pyramid = true;
                m_last_move.second_pyramid_index = first_pyramid_index;
                m_last_move.second_pyramid_row = first_pyramid_row;
                m_last_move.second_pyramid_col = first_pyramid_col;
                m_last_move.score_before = first_score_before;
                m_last_move.streak_before = first_streak_before;

                if (m_state == State::GameInProgress && !has_valid_moves())
                    check_for_game_over();
            } else {
                clear_selection();
            }
            return;
        }

        auto& waste_ref = stack_at_location(Waste);
        if (!waste_ref.is_empty()) {
            int waste_val = card_value(waste_ref.peek());
            if (card_val + waste_val == 13) {
                remove_waste_card();

                size_t pyramid_idx = i - PyramidFirst;
                size_t row = 0, col = 0;
                for (size_t r = 0; r < pyramid_rows; ++r) {
                    size_t cards = cards_per_row(r);
                    if (pyramid_idx < cards) {
                        row = r;
                        col = pyramid_idx;
                        break;
                    }
                    pyramid_idx -= cards;
                }

                clear_selection();
                remove_pyramid_card(row, col);
                m_last_move.waste_removed = true;

                if (m_state == State::GameInProgress && !has_valid_moves())
                    check_for_game_over();
                return;
            }
        }

        clear_selection();
        return;
    }

    clear_selection();
}

void Game::mouseup_event(GUI::MouseEvent& event)
{
    GUI::Frame::mouseup_event(event);
}

void Game::mousemove_event(GUI::MouseEvent& event)
{
    GUI::Frame::mousemove_event(event);
}

void Game::keydown_event(GUI::KeyEvent& event)
{
    if (event.key() == KeyCode::Key_F2) {
        setup();
        return;
    }

    if (event.key() == KeyCode::Key_Escape || event.key() == KeyCode::Key_Q) {
        GUI::Application::the()->quit();
        return;
    }

    event.ignore();
}

void Game::start_timer_if_necessary()
{
    if (on_game_start && m_state == State::WaitingForNewGame) {
        on_game_start();
        m_state = State::GameInProgress;
    }
}

}
