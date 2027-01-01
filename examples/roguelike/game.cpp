#include "game.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace rogue {
namespace {

constexpr int kBaseAtk = 5;
constexpr int kBaseDef = 1;
constexpr int kStartHp = 30;
constexpr int kSightRange = 7;

struct Room {
    int x, y, w, h;

    [[nodiscard]] Pos center() const { return {x + w / 2, y + h / 2}; }
    [[nodiscard]] bool touches(const Room &o) const
    {
        return x <= o.x + o.w && o.x <= x + w && y <= o.y + o.h && o.y <= y + h;
    }
};

bool in_map(Pos p) { return p.x >= 0 && p.y >= 0 && p.x < kMapW && p.y < kMapH; }

std::size_t tile_index(Pos p) { return static_cast<std::size_t>(p.y * kMapW + p.x); }

int distance(Pos a, Pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); }

int sign(int v) { return (v > 0) - (v < 0); }

} // namespace

std::uint64_t Rng::next()
{
    state += 0x9E3779B97F4A7C15u;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
    return z ^ (z >> 31);
}

int Rng::range(int lo, int hi)
{
    return lo + static_cast<int>(next() % static_cast<std::uint64_t>(hi - lo + 1));
}

std::string item_name(const Item &item)
{
    const std::string power = std::to_string(item.power);
    switch (item.kind) {
    case ItemKind::Potion: return "Potion (+" + power + " HP)";
    case ItemKind::Gold: return power + " gold";
    case ItemKind::Weapon: return "Sword (+" + power + " ATK)";
    case ItemKind::Armor: return "Armor (+" + power + " DEF)";
    }
    return {};
}

const char *enemy_name(EnemyKind kind)
{
    switch (kind) {
    case EnemyKind::Goblin: return "Goblin";
    case EnemyKind::Orc: return "Orc";
    case EnemyKind::Ogre: return "Ogre";
    }
    return "";
}

Game::Game(std::uint64_t game_seed) : seed(game_seed) { restart(); }

void Game::restart()
{
    floor = 1;
    turns = 0;
    gold = 0;
    hp = max_hp = kStartHp;
    status = Status::Playing;
    inventory.clear();
    weapon.reset();
    armor.reset();
    messages.clear();
    generate_floor();
    log("Find the stairs '>'. Escape floor " + std::to_string(kFinalFloor) +
        " to win, and beware the hulking Ogre 'O' that guards every floor.");
}

Tile Game::tile(Pos p) const { return in_map(p) ? tiles_[tile_index(p)] : Tile::Wall; }

void Game::set_tile(Pos p, Tile t)
{
    if (in_map(p)) {
        tiles_[tile_index(p)] = t;
    }
}

const Enemy *Game::enemy_at(Pos p) const
{
    const auto it = std::ranges::find_if(enemies, [p](const Enemy &e) { return e.covers(p); });
    return it == enemies.end() ? nullptr : &*it;
}

bool Game::fits(const Enemy &enemy, Pos at) const
{
    for (int y = at.y; y < at.y + enemy.size(); ++y) {
        for (int x = at.x; x < at.x + enemy.size(); ++x) {
            const Pos p{x, y};
            const Enemy *other = enemy_at(p);
            if (tile(p) != Tile::Floor || p == player || (other != nullptr && other != &enemy)) {
                return false;
            }
        }
    }
    return true;
}

// Rooms are {x, y, w, h}. The first one holds the player and is only a fallback.
void Game::spawn_ogre(const std::vector<std::array<int, 4>> &rooms)
{
    Enemy ogre;
    ogre.kind = EnemyKind::Ogre;
    ogre.hp = 18 + 2 * floor;
    ogre.atk = 6 + floor / 2;
    ogre.def = 1;

    std::vector<Pos> spots;
    for (const std::size_t first : {std::size_t{1}, std::size_t{0}}) {
        for (std::size_t i = first; i < rooms.size(); ++i) {
            const auto [rx, ry, rw, rh] = rooms[i];
            for (int y = ry; y + 1 < ry + rh; ++y) {
                for (int x = rx; x + 1 < rx + rw; ++x) {
                    ogre.pos = {x, y};
                    if (fits(ogre, ogre.pos) && distance(ogre.nearest(player), player) > 1) {
                        spots.push_back(ogre.pos);
                    }
                }
            }
        }
        if (!spots.empty()) {
            break;
        }
    }
    if (!spots.empty()) {
        ogre.pos = spots[static_cast<std::size_t>(
            rng_.range(0, static_cast<int>(spots.size()) - 1))];
        enemies.push_back(ogre);
    }
}

int Game::attack() const { return kBaseAtk + (weapon ? weapon->power : 0); }

int Game::defense() const { return kBaseDef + (armor ? armor->power : 0); }

void Game::log(std::string message)
{
    messages.push_back(std::move(message));
    if (messages.size() > kLogCapacity) {
        messages.erase(messages.begin());
    }
}

void Game::generate_floor()
{
    rng_.state = seed ^ (static_cast<std::uint64_t>(floor) * 0xD1B54A32D192ED03u);
    tiles_.fill(Tile::Wall);
    enemies.clear();
    floor_items.clear();

    std::vector<Room> rooms;
    for (int attempt = 0; attempt < 200 && rooms.size() < 8; ++attempt) {
        Room room{0, 0, rng_.range(5, 11), rng_.range(3, 6)};
        room.x = rng_.range(1, kMapW - room.w - 1);
        room.y = rng_.range(1, kMapH - room.h - 1);
        if (std::ranges::none_of(rooms, [&](const Room &other) { return room.touches(other); })) {
            rooms.push_back(room);
        }
    }
    // The first room always fits; guarantee a second one for the stairs.
    if (rooms.size() < 2) {
        rooms = {{2, 2, 8, 5}, {40, 14, 8, 5}};
    }

    for (const Room &room : rooms) {
        for (int y = room.y; y < room.y + room.h; ++y) {
            for (int x = room.x; x < room.x + room.w; ++x) {
                set_tile({x, y}, Tile::Floor);
            }
        }
    }
    for (std::size_t i = 1; i < rooms.size(); ++i) {
        Pos at = rooms[i - 1].center();
        const Pos to = rooms[i].center();
        const bool horizontal_first = rng_.range(0, 1) == 0;
        for (int leg = 0; leg < 2; ++leg) {
            const bool horizontal = (leg == 0) == horizontal_first;
            int &axis = horizontal ? at.x : at.y;
            const int goal = horizontal ? to.x : to.y;
            while (axis != goal) {
                set_tile(at, Tile::Floor);
                axis += sign(goal - axis);
            }
        }
        set_tile(at, Tile::Floor);
    }

    player = rooms.front().center();
    set_tile(rooms.back().center(), Tile::Stairs);

    const auto free_spot = [&](std::size_t first_room) -> std::optional<Pos> {
        for (int attempt = 0; attempt < 40; ++attempt) {
            const auto r = static_cast<std::size_t>(
                rng_.range(static_cast<int>(first_room), static_cast<int>(rooms.size()) - 1));
            const Room &room = rooms[r];
            const Pos p{rng_.range(room.x, room.x + room.w - 1),
                        rng_.range(room.y, room.y + room.h - 1)};
            if (tile(p) == Tile::Floor && p != player && enemy_at(p) == nullptr &&
                std::ranges::find(floor_items, p, &FloorItem::pos) == floor_items.end()) {
                return p;
            }
        }
        return std::nullopt;
    };

    std::vector<std::array<int, 4>> areas;
    for (const Room &room : rooms) {
        areas.push_back({room.x, room.y, room.w, room.h});
    }
    spawn_ogre(areas); // Before the others, while the rooms are still empty.

    const int enemy_count = 3 + floor;
    for (int i = 0; i < enemy_count; ++i) {
        if (const auto p = free_spot(1)) {
            const bool orc = rng_.range(1, 10) <= floor + 1;
            Enemy enemy;
            enemy.kind = orc ? EnemyKind::Orc : EnemyKind::Goblin;
            enemy.pos = *p;
            enemy.hp = (orc ? 14 : 8) + floor;
            enemy.atk = (orc ? 6 : 4) + floor / 2;
            enemy.def = orc ? 2 : 0;
            enemies.push_back(enemy);
        }
    }

    const std::array<Item, 6> loot = {{
        {ItemKind::Potion, 12},
        {ItemKind::Potion, 12},
        {ItemKind::Gold, rng_.range(5, 30)},
        {ItemKind::Gold, rng_.range(5, 30)},
        {ItemKind::Weapon, 1 + floor},
        {ItemKind::Armor, 1 + floor / 2},
    }};
    for (const Item &item : loot) {
        if (const auto p = free_spot(0)) {
            floor_items.push_back({*p, item});
        }
    }
}

bool Game::try_move(Pos target)
{
    if (status != Status::Playing || target == player || distance(target, player) != 1) {
        return false;
    }

    const auto enemy = std::ranges::find_if(
        enemies, [target](const Enemy &e) { return e.covers(target); });
    if (enemy != enemies.end()) {
        const int damage = std::max(1, attack() - enemy->def);
        enemy->hp -= damage;
        const std::string name = enemy_name(enemy->kind);
        if (enemy->hp <= 0) {
            log(enemy->kind == EnemyKind::Ogre
                    ? "You kill the Ogre. The whole floor shakes as the giant crashes down."
                    : "You kill the " + name + ".");
            enemies.erase(enemy);
        } else {
            std::string message = "You hit the " + name + " for " + std::to_string(damage) + ".";
            if (enemy->kind == EnemyKind::Ogre) {
                message += " The giant roars and still has " + std::to_string(enemy->hp) +
                           " HP left to crush you with.";
            }
            log(std::move(message));
        }
        end_turn();
        return true;
    }

    if (tile(target) == Tile::Wall) {
        log("A wall blocks the way.");
        return false;
    }

    player = target;
    if (tile(player) == Tile::Stairs) {
        ++turns;
        if (floor == kFinalFloor) {
            status = Status::Won;
            log("You escape the dungeon. Victory!");
        } else {
            ++floor;
            generate_floor();
            log("You descend to floor " + std::to_string(floor) +
                ". The air grows colder, and something heavy stirs in the dark.");
        }
        return true;
    }
    pick_up();
    end_turn();
    return true;
}

void Game::wait_turn()
{
    if (status == Status::Playing) {
        log("You wait.");
        end_turn();
    }
}

void Game::pick_up()
{
    const auto it = std::ranges::find(floor_items, player, &FloorItem::pos);
    if (it == floor_items.end()) {
        return;
    }
    if (it->item.kind == ItemKind::Gold) {
        gold += it->item.power;
    } else if (inventory.size() >= kInventoryCapacity) {
        log("Your pack is full.");
        return;
    } else {
        inventory.push_back(it->item);
    }
    log("You pick up " + item_name(it->item) + ".");
    floor_items.erase(it);
}

bool Game::use_item(std::size_t index)
{
    if (status != Status::Playing || index >= inventory.size()) {
        return false;
    }
    const Item item = inventory[index];
    if (item.kind == ItemKind::Potion) {
        if (hp == max_hp) {
            log("You are already at full health.");
            return false;
        }
        hp = std::min(max_hp, hp + item.power);
        inventory.erase(inventory.begin() + static_cast<std::ptrdiff_t>(index));
        log("You drink the potion.");
    } else {
        std::optional<Item> &slot = item.kind == ItemKind::Weapon ? weapon : armor;
        if (slot) {
            inventory[index] = *slot;
        } else {
            inventory.erase(inventory.begin() + static_cast<std::ptrdiff_t>(index));
        }
        slot = item;
        log("You equip " + item_name(item) + ".");
    }
    end_turn();
    return true;
}

void Game::end_turn()
{
    ++turns;
    for (Enemy &enemy : enemies) {
        const Pos near = enemy.nearest(player);
        const int d = distance(near, player);
        if (d == 1) {
            const int damage = std::max(1, enemy.atk - defense());
            hp = std::max(0, hp - damage);
            log(std::string("The ") + enemy_name(enemy.kind) + " hits you for " +
                std::to_string(damage) + ".");
            if (hp == 0) {
                status = Status::Dead;
                log("You die. Press R to restart.");
                return;
            }
        } else if (d <= kSightRange) {
            const int dx = sign(player.x - near.x);
            const int dy = sign(player.y - near.y);
            for (const Pos step : {Pos{dx, dy}, Pos{dx, 0}, Pos{0, dy}}) {
                const Pos next{enemy.pos.x + step.x, enemy.pos.y + step.y};
                if (next != enemy.pos && fits(enemy, next)) {
                    enemy.pos = next;
                    break;
                }
            }
        }
    }
}

} // namespace rogue
