#pragma once

#include <cstdint>
#include <array>
#include <mutex>
#include <cstddef>
#include <optional>

// How many bits the transposition table keys should be.
constexpr inline uint32_t TRANSPOSITION_TABLE_BITS = 22;
constexpr inline uint32_t TRANSPOSITION_TABLE_SIZE = 1u << TRANSPOSITION_TABLE_BITS;
constexpr inline hash_t HASH_MASK = (1 << TRANSPOSITION_TABLE_BITS) - 1;
// Sharding keeps lock contention low when several search threads share the TT.
constexpr inline size_t TT_SHARDS = 64;
constexpr inline size_t TT_SHARD_MASK = TT_SHARDS - 1;

enum class NodeType {
	EXACT,
	LOWER_BOUND,
	UPPER_BOUND
};
struct TranspositionTableEntry {
	hash_t hash = 0;
	uint32_t bestMove = 0;
	// 0 is never a real depth, so it also marks an unused slot.
	depth_t depth = 0;
	// Generation counter: entries from older generations are replaced first.
	uint16_t age = 0;
	eval_t eval = 0;
	NodeType nodeType = NodeType::EXACT;
	bool valid = false;
};

class TranspositionTable {
private:
	std::array<TranspositionTableEntry, TRANSPOSITION_TABLE_SIZE> table{};
	std::array<std::mutex, TT_SHARDS> locks{};
	std::array<size_t, TT_SHARDS> counts{};

	static constexpr size_t shardFor(hash_t maskedHash) {
		return maskedHash & TT_SHARD_MASK;
	}
public:
	size_t size = 0;

	std::optional<TranspositionTableEntry> get(hash_t hash) {
		hash_t maskedHash = hash & HASH_MASK;
		std::lock_guard<std::mutex> guard(locks[shardFor(maskedHash)]);
		TranspositionTableEntry &entry = table[maskedHash];
		if(entry.valid && entry.hash == hash) {
			return entry; // copy out: the slot may be overwritten after unlock
		}
		return std::nullopt;
	}

	void put(hash_t hash, uint32_t bestMove, depth_t depth, uint16_t age, eval_t eval, NodeType nodeType) {
		hash_t maskedHash = hash & HASH_MASK;
		size_t shard = shardFor(maskedHash);
		std::lock_guard<std::mutex> guard(locks[shard]);
		TranspositionTableEntry &entry = table[maskedHash];
		if(!entry.valid) {
			entry.valid = true;
			counts[shard]++;
			size++;
		}
		// Depth-preferred replacement with generation aging: deeper entries win
		// within the same generation; any entry from an older generation loses.
		bool replace = entry.depth == 0 || age > entry.age || (age == entry.age && depth >= entry.depth);
		if(replace) {
			entry.hash = hash;
			entry.bestMove = bestMove;
			entry.depth = depth;
			entry.age = age;
			entry.eval = eval;
			entry.nodeType = nodeType;
		}
	}

	void clear() {
		for(size_t shard = 0; shard < TT_SHARDS; shard++) {
			std::lock_guard<std::mutex> guard(locks[shard]);
			counts[shard] = 0;
		}
		for(TranspositionTableEntry &entry : table) entry = TranspositionTableEntry{};
		size = 0;
	}
};
