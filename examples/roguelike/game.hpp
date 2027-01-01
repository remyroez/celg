// Turn-based game rules. Knows nothing about rendering or celg.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rogue {

inline constexpr int kMapW = 60;
inline constexpr int kMapH = 23;
inline constexpr int kFinalFloor = 5;
inline constexpr std::size_t kInventoryCapacity = 10;
inline constexpr std::size_t kLogCapacity = 6;

struct Pos {
    int x = 0;
    int y = 0;
    friend bool operator==(const Pos &, const Pos &) = default;
};

enum class Tile : std::uint8_t { Wall, Floor, Stairs };
enum class ItemKind : std::uint8_t { Potion, Gold, Weapon, Armor };
enum class EnemyKind : std::uint8_t { Goblin, Orc };
enum class Status : std::uint8_t { Playing, Dead, Won };

struct Item {
    ItemKind kind = ItemKind::Potion;
    int power = 0; // Heal amount, gold value, ATK or DEF bonus.
};

struct FloorItem {
    Pos pos;
    Item item;
};

struct Enemy {
    EnemyKind kind = EnemyKind::Goblin;
    Pos pos;
    int hp = 0;
    int atk = 0;
    int def = 0;
};

// Portable deterministic generator (splitmix64).
struct Rng {
    std::uint64_t state = 0;
    std::uint64_t next();
    int range(int lo, int hi); // Inclusive.
};

std::string item_name(const Item &item);
const char *enemy_name(EnemyKind kind);

class Game {
public:
    explicit Game(std::uint64_t seed);

    void restart(); // Same seed, same dungeon.

    // Moves to, or attacks, an adjacent cell. True if a turn was spent.
    bool try_move(Pos target);
    void wait_turn();
    // Drinks or equips an inventory entry. True if a turn was spent.
    bool use_item(std::size_t index);
    void log(std::string message);

    [[nodiscard]] Tile tile(Pos p) const; // Wall outside the map.
    void set_tile(Pos p, Tile t);
    [[nodiscard]] const Enemy *enemy_at(Pos p) const;
    [[nodiscard]] int attack() const;
    [[nodiscard]] int defense() const;

    std::uint64_t seed = 0;
    int floor = 1;
    int turns = 0;
    int gold = 0;
    int hp = 0;
    int max_hp = 0;
    Status status = Status::Playing;
    Pos player;
    std::vector<Enemy> enemies;
    std::vector<FloorItem> floor_items;
    std::vector<Item> inventory;
    std::optional<Item> weapon;
    std::optional<Item> armor;
    std::vector<std::string> messages;

private:
    void generate_floor();
    void pick_up();
    void end_turn();

    std::array<Tile, static_cast<std::size_t>(kMapW * kMapH)> tiles_{};
    Rng rng_;
};

} // namespace rogue
