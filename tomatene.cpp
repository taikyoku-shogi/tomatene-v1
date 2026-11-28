#include <iostream>
#include <fstream>
#include <sstream>
#include <chrono>
#include <cmath>
#include <atomic>
#include <thread>
#include <optional>
#include <algorithm>

#include <frozen/unordered_map.h>
#include <frozen/string.h>

#define ENGINE_NAME "Tomatene"
#define ENGINE_DESC "Experimental taikyoku shogi engine"
#define ENGINE_AUTHOR "s1050613"
#define ENGINE_VERSION std::format("v1 {} {}", __DATE__, __TIME__)

// Centipawns
typedef int32_t eval_t;
typedef uint8_t depth_t;
typedef uint64_t hash_t;

#include "transpositionTable.h"

inline constexpr eval_t MAX_EVAL = 100000000;
// Search depth cap. Kept small because the proof-of-concept search is expensive.
inline constexpr depth_t MAX_DEPTH = 3;
// Undo history must cover perft depth AND search depth + quiescence depth.
inline constexpr depth_t MAX_PERFT_DEPTH = 16;
inline constexpr float ESTIMATED_GAME_LENGTH = 900;

constexpr std::vector<std::string> splitString(std::string str, char delimiter) {
	std::vector<std::string> res;
	std::stringstream ss(str);
	std::string token;
	while(std::getline(ss, token, delimiter)) {
		res.push_back(token);
	}
	return res;
}

// adapted from https://stackoverflow.com/a/58048821
constexpr std::vector<std::string_view> splitStringView(const std::string_view str, const char delimeter = ',') {
	std::vector<std::string_view> res;
	int left = 0;
	int right = -1;
	for(int i = 0; i < static_cast<int>(str.size()); i++) {
		if(str[i] == delimeter) {
			left = right;
			right = i;
			int index = left + 1;
			int length = right - index;
			
			std::string_view column(str.data() + index, length);
			res.push_back(column);
		}
	}
	const std::string_view finalColumn(str.data() + right + 1, str.size() - right - 1);
	res.push_back(finalColumn);
	return res;
}
template <typename T>
constexpr T stringViewToNum(std::string_view str) {
	T value = 0;
	std::from_chars(str.data(), str.data() + str.size(), value);
	return value;
}
std::string textAfter(std::string str, std::string target) {
	size_t i = str.find(target);
	if(i == std::string::npos) {
		return "";
	}
	return str.substr(i + 1);
}
std::string getItem(std::vector<std::string> vec, size_t index) {
	if(index >= vec.size()) {
		return ""; // WHYYYY C++ DOESN'T HAVE THIS.....
	}
	return vec[index];
}
constexpr inline bool isNumber(char c) {
	return c >= '0' && c <= '9';
}
constexpr bool isNumber(std::string_view str) {
	for(char c : str) {
		if(!isNumber(c)) {
			return false;
		}
	}
	return true;
}
constexpr inline bool isLetter(char c) {
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
constexpr inline bool isUppercaseLetter(char c) {
	return c >= 'A' && c <= 'Z';
}
constexpr inline char capitaliseLetter(char c) {
	if(isUppercaseLetter(c)) {
		return c;
	}
	return c - ('a' - 'A');
}
constexpr inline std::string capitaliseString(std::string s) {
	std::string res(s.size(), '\0');
	std::transform(s.begin(), s.end(), res.begin(), [](auto c) {
		return capitaliseLetter(c);
	});
	return res;
}
constexpr inline std::string lowercaseString(std::string s) {
	std::string res(s.size(), '\0');
	std::transform(s.begin(), s.end(), res.begin(), [](auto c) {
		return std::tolower(c);
	});
	return res;
}
template <typename T>
T sign(T x) {
	return (x > 0) - (x < 0);
}

struct PieceSpecies {
	enum Type : uint16_t {
		None,
		#define Piece(code, promo, move) code,
			#include "pieces.inc"
		#undef Piece
		TotalCount
	};
};

inline constexpr bool isLionLikePiece(PieceSpecies::Type pieceSpecies) {
	return pieceSpecies == PieceSpecies::L || pieceSpecies == PieceSpecies::FFI || pieceSpecies == PieceSpecies::BS || pieceSpecies == PieceSpecies::H;
}
inline constexpr bool isRangeCapturingPiece(PieceSpecies::Type pieceSpecies) {
	return pieceSpecies == PieceSpecies::GG || pieceSpecies == PieceSpecies::VG || pieceSpecies == PieceSpecies::FLG || pieceSpecies == PieceSpecies::AG || pieceSpecies == PieceSpecies::FID || pieceSpecies == PieceSpecies::FCR;
}

struct Vec2 {
	int8_t x;
	int8_t y;
	
	static constexpr Vec2 fromIndex(size_t index) {
		return Vec2{ static_cast<int8_t>(index % 36), static_cast<int8_t>(index / 36) };
	} 
	constexpr size_t toIndex() const {
		return x + 36 * y;
	}
	constexpr float magnitude() const {
		return std::sqrt(x * x + y * y);
	}
	constexpr Vec2 operator+(const Vec2 &other) const {
		return { static_cast<int8_t>(x + other.x), static_cast<int8_t>(y + other.y) };
	}
	constexpr Vec2 operator+(const int other) const {
		return { static_cast<int8_t>(x + other), static_cast<int8_t>(y + other) };
	}
	constexpr Vec2 operator-(const Vec2 &other) const {
		return { static_cast<int8_t>(x - other.x), static_cast<int8_t>(y - other.y) };
	}
	constexpr Vec2& operator+=(const Vec2 &other) {
		x += other.x;
		y += other.y;
		return *this;
	}
	constexpr bool operator==(const Vec2&) const = default;
};
struct Slide {
	Vec2 dir;
	uint8_t range;
	
	bool operator==(const Slide&) const = default;
};
// these could be simplified
struct CompoundMoveStep1 {
	std::vector<Slide> slides;
	std::vector<Vec2> jumps;
	bool canContinueAfterCapture;
};
struct CompoundMoveStep2 {
	std::vector<Slide> slides;
	std::vector<Vec2> jumps;
};
struct CompoundMove {
	CompoundMoveStep1 firstStep;
	CompoundMoveStep2 secondStep;
};
struct Movements {
	std::vector<Slide> slides;
	std::vector<Vec2> jumps;
	std::vector<Vec2> tripleSlashedArrowDirs;
	std::vector<CompoundMove> compoundMoves;
};

struct PieceInfo {
	std::string name;
	PieceSpecies::Type promotion;
	Movements movements;
};
#define UNPAREN(...) __VA_ARGS__
const std::array<PieceInfo, 302> PieceTable = { {
	{ "[None]", PieceSpecies::None, {} },
	#define Piece(code, promo, move) { #code, PieceSpecies::promo, UNPAREN move },
		#include "pieces.inc"
	#undef Piece
} };

float getDirectionValue(Vec2 dir) {
	if(!dir.x && dir.y > 0) {
		// straight forward
		return 1;
	}
	if(dir.y > 0) {
		// diagonally forward
		return 0.8;
	}
	if(dir.x && !dir.y) {
		// sideways
		return 0.75;
	}
	if(dir.x) {
		// diagonally backwards
		return 0.65;
	}
	// straight backwards
	return 0.6;
}
inline std::array<eval_t, 302> calculateBasePieceValues() {
	const float basePieceValue = 100;
	const float movementFactor = 5;
	const float rangeCapturingFactor = 15;
	const float jumpFactor = 3;
	const float tripleSlashedArrowFactor = 3; // this is on top of the factor of 35 for the unlimited range
	const float doubleCaptureFactor = 50;
	const float unableToReachOtherColouredSquaresFactor = 0.6;
	const float royalBonus = 100000;
	
	std::array<eval_t, 302> values;
	values[0] = 0;
	for(int pieceSpecies = 1; pieceSpecies < 302; pieceSpecies++) {
		const Movements &movements = PieceTable[pieceSpecies].movements;
		bool canReachOtherColouredSquares = false;
		float movementValue = 0;
		for(const auto &slide : movements.slides) {
			bool isRangeCapturingSlide = isRangeCapturingPiece(static_cast<PieceSpecies::Type>(pieceSpecies)) && slide.range == 35;
			movementValue += slide.range * (isRangeCapturingSlide? rangeCapturingFactor : 1) * getDirectionValue(slide.dir);
			if(slide.dir.x % 2 || slide.dir.y % 2) {
				canReachOtherColouredSquares = true;
			}
		}
		for(const auto &jump : movements.jumps) {
			movementValue += jump.magnitude() * getDirectionValue(jump) * (std::abs(jump.x) > 1 || std::abs(jump.y) > 1? jumpFactor : 1);
			if(jump.x % 2 || jump.y % 2) {
				canReachOtherColouredSquares = true;
			}
		}
		for(Vec2 tripleSlashedArrowDir : movements.tripleSlashedArrowDirs) {
			movementValue += 35 * tripleSlashedArrowFactor * getDirectionValue(tripleSlashedArrowDir);
			if(tripleSlashedArrowDir.x % 2 || tripleSlashedArrowDir.y % 2) {
				canReachOtherColouredSquares = true;
			}
		}
		for(CompoundMove compoundMove : movements.compoundMoves) {
			float firstStepValue = 0;
			for(const auto &slide : compoundMove.firstStep.slides) {
				float slideValue = slide.range * getDirectionValue(slide.dir);
				movementValue += slideValue;
				firstStepValue += slideValue;
				if(slide.dir.x % 2 || slide.dir.y % 2) {
					canReachOtherColouredSquares = true;
				}
			}
			for(const auto &jump : compoundMove.firstStep.jumps) {
				float jumpValue = jump.magnitude() * getDirectionValue(jump);
				movementValue += jumpValue * (std::abs(jump.x) > 1 || std::abs(jump.y) > 1? jumpFactor : 1);
				firstStepValue += jumpValue;
				if(jump.x % 2 || jump.y % 2) {
					canReachOtherColouredSquares = true;
				}
			}
			if(compoundMove.firstStep.canContinueAfterCapture) {
				firstStepValue *= doubleCaptureFactor;
			}
			
			firstStepValue = std::pow(firstStepValue, 0.7);
			
			for(const auto &slide : compoundMove.secondStep.slides) {
				float slideValue = slide.range * getDirectionValue(slide.dir);
				movementValue += slideValue * firstStepValue;
				if(slide.dir.x % 2 || slide.dir.y % 2) {
					canReachOtherColouredSquares = true;
				}
			}
			for(const auto &jump : compoundMove.secondStep.jumps) {
				float jumpValue = jump.magnitude() * getDirectionValue(jump) * (std::abs(jump.x) > 1 || std::abs(jump.y) > 1? jumpFactor : 1);
				movementValue += jumpValue * firstStepValue;
				if(jump.x % 2 || jump.y % 2) {
					canReachOtherColouredSquares = true;
				}
			}
		}
		if(!canReachOtherColouredSquares) {
			movementValue *= unableToReachOtherColouredSquaresFactor;
		}
		values[pieceSpecies] = basePieceValue + movementValue * movementFactor;
	}
	
	// normalise so pawns are 100
	eval_t pawnValue = values[PieceSpecies::P];
	for(int pieceSpecies = 1; pieceSpecies < 302; pieceSpecies++) {
		values[pieceSpecies] *= 100;
		values[pieceSpecies] /= pawnValue;
		if(pieceSpecies == PieceSpecies::K || pieceSpecies == PieceSpecies::CP) {
			values[pieceSpecies] += royalBonus;
		}
	}
	return values;
}
const std::array<eval_t, 302> basePieceValues = calculateBasePieceValues();

inline constexpr frozen::unordered_map<frozen::string, uint16_t, PieceSpecies::TotalCount - 1> PieceSpeciesToId = {
	#define Piece(code, promo, move) { #code, PieceSpecies::code },
		#include "pieces.inc"
	#undef Piece
};
struct PieceIdsWrapper {
	inline constexpr uint16_t operator[](std::string_view species) const {
		return PieceSpeciesToId.at(species);
	}
};
inline constexpr PieceIdsWrapper pieceIds;

TranspositionTable transpositionTable;

// Per-thread heuristics: Lazy SMP workers must not race on these.
thread_local std::array<std::array<uint32_t, MAX_DEPTH + 1>, 2> killerMoves{};
thread_local std::array<std::array<int32_t, 1296>, 1296> historyTable{};
inline constexpr int32_t HISTORY_MAX = 1 << 20;
inline constexpr depth_t MAX_QUIET_DEPTH = 2;
// Taikyoku Shogi has a huge capture branching factor; only the best few are
// examined per quiescence node to keep the tree bounded.
inline constexpr size_t MAX_QUIET_MOVES = 8;

bool atsiInitialised = false;
// Protocol frontends are thin adapters over the same GameState and search.
enum class Protocol { AtsiV0, Usi };
Protocol activeProtocol = Protocol::AtsiV0;
bool protocolQuit = false;
uint8_t player = 0;
float startingTime = 0;
float timeIncrement = 0;

std::string stringifyBoardPos(Vec2 pos) {
	int8_t file = 36 - pos.x;
	std::string rank(1, 'a' + (pos.y % 26)); // I love c++
	if(pos.y >= 26) {
		rank += rank;
	}
	return std::to_string(file) + rank;
}
constexpr inline uint32_t createMove(Vec2 src, Vec2 dest, bool rangeCaptures = false, bool didMiddleStep = false, Vec2 middleStep = { -1, -1 }) {
	// std::cout << "log Creating move: "<< std::to_string(srcX) << " " << std::to_string(srcY) << " " << std::to_string(destX) << " " << std::to_string(destY) << std::endl;
	return didMiddleStep << 29 | (middleStep.x + 1) << 27 | (middleStep.y + 1) << 25 | rangeCaptures << 24 | src.x << 18 | src.y << 12 | dest.x << 6 | dest.y;
}
inline constexpr Vec2 getMoveSrcPos(uint32_t move) {
	return Vec2{ static_cast<int8_t>((move >> 18) & 0b111111), static_cast<int8_t>((move >> 12) & 0b111111) };
}
inline constexpr Vec2 getMoveDestPos(uint32_t move) {
	return Vec2{ static_cast<int8_t>((move >> 6) & 0b111111), static_cast<int8_t>(move & 0b111111) };
}
inline constexpr bool doesMoveRangeCapture(uint32_t move) {
	return (move >> 24) & 1;
}
inline constexpr bool doesMoveHaveMiddleStep(uint32_t move) {
	return move >> 29;
}
inline constexpr Vec2 getMoveMiddleStep(uint32_t move) {
	return { static_cast<int8_t>(((move >> 27) & 0b11) - 1), static_cast<int8_t>(((move >> 25) & 0b11) - 1) };
}
// Compact notation for USI-style frontends: positions are concatenated
// instead of separated by spaces ("19aa19x" instead of "19aa 19x").
std::string stringifyMoveUsi(uint32_t move) {
	Vec2 src = getMoveSrcPos(move);
	std::string result = stringifyBoardPos(src) + stringifyBoardPos(getMoveDestPos(move));
	if(doesMoveHaveMiddleStep(move)) result += stringifyBoardPos(src + getMoveMiddleStep(move));
	return result;
}

std::string stringifyMove(uint32_t move) {
	Vec2 srcPos = getMoveSrcPos(move);
	Vec2 destPos = getMoveDestPos(move);
	
	// std::cout << "log stringifyMove = " << std::to_string(srcX) << " " << std::to_string(srcY) << " " << std::to_string(destX) << " " << std::to_string(destY) << std::endl;
	std::string moveStr = stringifyBoardPos(srcPos) + " " + stringifyBoardPos(destPos);
	
	if(doesMoveHaveMiddleStep(move)) {
		Vec2 middleStep = getMoveMiddleStep(move);
		moveStr += " " + stringifyBoardPos(srcPos + middleStep);
	}
	
	return moveStr;
}

// hacky wrapper around a uint16_t lol
struct Piece {
	uint16_t value;
	
	constexpr operator uint16_t() const {
		return value;
	}
	
	static inline constexpr Piece create(std::string_view species, bool canPromote, uint8_t owner) {
		uint16_t id = pieceIds[species];
		return create(id, canPromote, owner);
	}
	static inline constexpr Piece create(uint16_t id, bool canPromote, uint8_t owner) {
		// std::cout << "creating piece " << species << " = " << id << std::endl;
		return Piece { static_cast<uint16_t>((owner << 10) | (canPromote << 9) | id) };
	}
	
	constexpr inline uint8_t getOwner() const {
		return value >> 10;
	}
	inline uint16_t canPromote() const {
		return ((value >> 9) & 1) && PieceTable[getSpecies()].promotion != 0;
	}
	constexpr inline PieceSpecies::Type getSpecies() const {
		return static_cast<PieceSpecies::Type>(value & 0b111111111);
	}
	constexpr inline bool isRoyal() const {
		uint16_t pieceSpecies = getSpecies();
		return pieceSpecies == PieceSpecies::K || pieceSpecies == PieceSpecies::CP;
	}
	constexpr inline uint8_t getRank() const {
		if(isRoyal()) return 4;
		uint16_t pieceSpecies = getSpecies();
		if(pieceSpecies == PieceSpecies::GG) return 3;
		if(pieceSpecies == PieceSpecies::VG) return 2;
		if(pieceSpecies == PieceSpecies::FLG) return 1;
		if(pieceSpecies == PieceSpecies::AG) return 1;
		if(pieceSpecies == PieceSpecies::FID) return 1;
		if(pieceSpecies == PieceSpecies::FCR) return 1;
		return 0;
	}
	constexpr inline bool isInPromotionZone(int8_t y) const {
		return getOwner()? y > 24 : y < 11;
	}
};

constexpr eval_t evalPiece(Piece piece, Vec2 pos) {
	if(!piece) return 0;
	auto [x, y] = pos;
	uint8_t owner = piece.getOwner();
	// flip x and y to be relative to the piece. 0 means to the left of the piece or the back of the board behind the piece.
	if(owner) {
		x = 35 - x;
	} else {
		y = 35 - y;
	}
	
	uint16_t species = piece.getSpecies();
	eval_t pieceBaseEval = basePieceValues[species];
	if(piece.canPromote()) {
		pieceBaseEval += basePieceValues[PieceTable[species].promotion] / 10;
	}
	eval_t horizontalCenterBonus = 18 - std::abs(x - 17.5f);
	eval_t verticalCenterBonus = std::min(y, static_cast<int8_t>(25));
	
	eval_t manhattenDistanceFromRoyals = std::abs(x - 17.5f) + y;
	eval_t protectingRoyalsBonus = manhattenDistanceFromRoyals <= 4? 2000 : 0;
	
	eval_t manhattenDistanceFromOpponentRoyals = std::abs(x - 17.5f) + 35 - y;
	eval_t attackingOpponentRoyalsBonus = manhattenDistanceFromOpponentRoyals < 8? 2000 + (7 - manhattenDistanceFromOpponentRoyals) * 200 : 0;
	
	return pieceBaseEval + horizontalCenterBonus + verticalCenterBonus + horizontalCenterBonus * verticalCenterBonus / 2 + protectingRoyalsBonus + attackingOpponentRoyalsBonus;
}

inline constexpr bool isPosWithinBounds(Vec2 pos) {
	return pos.x >= 0 && pos.x < 36 && pos.y >= 0 && pos.y < 36;
}
inline bool inPromotionZone(uint8_t owner, int8_t y) {
	return owner? y > 24 : y < 11;
}
inline constexpr Vec2 movementDirToBoardDir(Vec2 movementDir, uint8_t pieceOwner) {
	return pieceOwner? Vec2{ static_cast<int8_t>(-movementDir.x), movementDir.y } : Vec2{ movementDir.x, static_cast<int8_t>(-movementDir.y) };
}

// ── NNUE ────────────────────────────────────────────────────────────────────
// A small quantized network: piece/zone features -> 32 ReLU neurons -> score.
// The accumulator is updated incrementally whenever a square changes, so an
// evaluation at a leaf is O(hidden) instead of O(pieces * hidden).
inline constexpr int NNUE_ZONES = 16;      // 4x4 coarse board zones
inline constexpr size_t NNUE_HIDDEN = 32;
inline constexpr int NNUE_QUANT = 16;
inline constexpr size_t NNUE_INPUTS = 302 * NNUE_ZONES;

struct NnueNetwork {
	std::array<int16_t, NNUE_INPUTS * NNUE_HIDDEN> w1{};
	std::array<int16_t, NNUE_HIDDEN> w2{};
	std::array<int16_t, NNUE_HIDDEN> bias{};
	bool loaded = false;

	bool load(std::string_view path) {
		std::ifstream file(std::string(path), std::ios::binary);
		if(!file) return false;
		char magic[4];
		file.read(magic, 4);
		if(std::string_view(magic, 4) != "TNN1") return false;
		uint32_t inputs = 0, hidden = 0;
		file.read(reinterpret_cast<char*>(&inputs), sizeof(inputs));
		file.read(reinterpret_cast<char*>(&hidden), sizeof(hidden));
		if(inputs != NNUE_INPUTS || hidden != NNUE_HIDDEN) return false;
		file.read(reinterpret_cast<char*>(w1.data()), w1.size() * sizeof(int16_t));
		file.read(reinterpret_cast<char*>(w2.data()), w2.size() * sizeof(int16_t));
		file.read(reinterpret_cast<char*>(bias.data()), bias.size() * sizeof(int16_t));
		if(!file) return false;
		loaded = true;
		return true;
	}

	bool save(std::string_view path) const {
		std::ofstream file(std::string(path), std::ios::binary);
		if(!file) return false;
		file.write("TNN1", 4);
		uint32_t inputs = NNUE_INPUTS, hidden = NNUE_HIDDEN;
		file.write(reinterpret_cast<const char*>(&inputs), sizeof(inputs));
		file.write(reinterpret_cast<const char*>(&hidden), sizeof(hidden));
		file.write(reinterpret_cast<const char*>(w1.data()), w1.size() * sizeof(int16_t));
		file.write(reinterpret_cast<const char*>(w2.data()), w2.size() * sizeof(int16_t));
		file.write(reinterpret_cast<const char*>(bias.data()), bias.size() * sizeof(int16_t));
		return static_cast<bool>(file);
	}
};

NnueNetwork nnueNet;
bool nnueEnabled = false;
class GameState;
void nnueReset(GameState &gameState);

inline size_t nnueFeatureIndex(uint16_t species, Vec2 pos) {
	size_t zone = static_cast<size_t>(pos.x / 9) + 4 * static_cast<size_t>(pos.y / 9);
	return static_cast<size_t>(species) * NNUE_ZONES + zone;
}
inline size_t nnueMirrorFeatureIndex(uint16_t species, Vec2 pos) {
	size_t zone = static_cast<size_t>(3 - pos.x / 9) + 4 * static_cast<size_t>(3 - pos.y / 9);
	return static_cast<size_t>(species) * NNUE_ZONES + zone;
}

void nnueApplySquare(std::array<int32_t, NNUE_HIDDEN> acc[2], Vec2 pos, Piece oldPiece, Piece newPiece) {
	if(!nnueEnabled) return;
	auto apply = [&](Piece piece, int sign) {
		if(!piece) return;
		size_t whiteFeature = nnueFeatureIndex(piece.getSpecies(), pos);
		size_t blackFeature = nnueMirrorFeatureIndex(piece.getSpecies(), pos);
		bool blackPiece = piece.getOwner() != 0;
		int whiteSign = blackPiece? -sign : sign;
		int blackSign = blackPiece? sign : -sign;
		for(size_t j = 0; j < NNUE_HIDDEN; j++) {
			acc[0][j] += static_cast<int32_t>(nnueNet.w1[whiteFeature * NNUE_HIDDEN + j]) * whiteSign;
			acc[1][j] += static_cast<int32_t>(nnueNet.w1[blackFeature * NNUE_HIDDEN + j]) * blackSign;
		}
	};
	apply(oldPiece, -1);
	apply(newPiece, 1);
}

eval_t nnueEvaluate(const GameState &gameState);

// this file relies on Piece. I'm too lazy to add proper header files.
#include "zobristHashes.h"
#include "boardPosBitset.h"

class BidirectionalAttackMap {
private:
	std::array<BoardPosBitset, 1296> attackMap{};
	std::array<BoardPosBitset, 1296> reverseAttackMap{};
	inline constexpr void insertReverse(const size_t srcI, const size_t targetI) {
		reverseAttackMap[targetI].insert(srcI);
	}
	inline constexpr void eraseReverse(const size_t srcI, const size_t targetI) {
		reverseAttackMap[targetI].erase(srcI);
	}
public:
	inline constexpr const BoardPosBitset &getReverseAttacks(const Vec2 src) const {
		return reverseAttackMap[src.toIndex()];
	}
	inline constexpr void setAttacks(size_t srcI, const BoardPosBitset &attacks) {
		BoardPosBitset &currentAttacks = attackMap[srcI];
		
		// find the changed attacks and update them accordingly
		currentAttacks.bitTransformForEach(attacks, [](uint64_t oldW, uint64_t newW) {
			// doing a single xor operation rather than two & ~ operations is a bit faster
			return oldW ^ newW;
		}, [this, srcI, &attacks](size_t targetI) {
			if(attacks.contains(targetI)) {
				insertReverse(srcI, targetI);
			} else {
				eraseReverse(srcI, targetI);
			}
		});
		
		currentAttacks = attacks;
	}
	inline constexpr void clearAttacks(size_t srcI) {
		BoardPosBitset &currentAttacks = attackMap[srcI];
		
		currentAttacks.forEach([this, srcI](size_t targetI) {
			eraseReverse(srcI, targetI);
		});
		currentAttacks.clear();
	}
};

template <typename T, size_t Capacity>
class StaticVector {
private:
	std::array<T, Capacity> data;
	size_t currentSize = 0;
public:
	inline constexpr void push_back(const T &value) {
		if(currentSize >= Capacity) {
			throw std::runtime_error("StaticVector error: Capacity exceeded!");
		}
		data[currentSize++] = value;
	}
	inline constexpr void pop_back() {
		if(!currentSize) {
			throw std::runtime_error("StaticVector error: Cannot pop, already empty!");
		}
		currentSize--;
	}
	inline constexpr size_t size() {
		return currentSize;
	}
	inline constexpr T& back() {
		if(!currentSize) {
			throw std::runtime_error("StaticVector error: Cannot call back(), empty!");
		}
		return data[currentSize - 1];
	}
	inline constexpr const T& back() const {
		if(!currentSize) {
			throw std::runtime_error("StaticVector error: Cannot call back(), empty!");
		}
		return data[currentSize - 1];
	}
	inline constexpr T* begin() {
		return data.data();
	}
	inline constexpr T* end() {
		return data.data() + currentSize;
	}
};
struct UndoSquare {
	Vec2 pos;
	Piece oldPiece;
};

class GameState {
private:
	std::array<Piece, 1296> board{};
	BoardPosBitset occupancyBitset{};
	std::array<BoardPosBitset, 2> playerOccupancyBitsets{};
	BidirectionalAttackMap bidirectionalAttackMap;
	// Squares that need to recalculate their attack map and their moves
	BoardPosBitset squaresNeedingMoveRecalculation;
	std::array<std::array<std::vector<uint32_t>, 1296>, 2> movesPerSquarePerPlayer;
	// Keeps track of all the squares changed during a move, so that it can quickly unmake the move.
	StaticVector<StaticVector<UndoSquare, 36>, MAX_PERFT_DEPTH> undoStack;
	std::vector<hash_t> positionHashHistory;
	int positionHashHistorySize = 0;
	
	void setSquare(Vec2 pos, Piece piece, bool regenerateMoves = true, bool saveToUndoStack = false) {
		uint8_t pieceOwner = piece.getOwner();
		Piece oldPiece = getSquare(pos);
		if(piece == oldPiece) return; // idk why
		if(saveToUndoStack) {
			UndoSquare undoSquare = { pos, oldPiece };
			undoStack.back().push_back(undoSquare);
		}
		if(oldPiece) {
			uint8_t oldPieceOwner = oldPiece.getOwner();
			absEval -= evalPiece(oldPiece, pos) * (oldPieceOwner? -1 : 1);
			if(oldPiece.isRoyal()) {
				royalsLeft[oldPieceOwner]--;
			}
			playerOccupancyBitsets[oldPieceOwner].erase(pos);
			hash ^= ZobristHashes::getHash(oldPiece, pos);
			if(regenerateMoves) {
				squaresNeedingMoveRecalculation.insert(pos);
				bidirectionalAttackMap.getReverseAttacks(pos).forEach([&](size_t i) {
					Vec2 attackingPos = Vec2::fromIndex(i);
					Piece attackingPiece = getSquare(attackingPos);
					if(!attackingPiece) {
						// IDK why this happens sometimes
						return;
					}
					if(isRangeCapturingPiece(attackingPiece.getSpecies())) {
						uint8_t oldPieceRank = oldPiece.getRank();
						uint8_t newPieceRank = piece.getRank();
						uint8_t attackingPieceRank = attackingPiece.getRank();
						// if the rank makes a difference to the range capturing piece which is attacking this square, it needs to recalculate the attack map - it will be attacking more/less squares. if the relative rank doesn't change however, it doesn't need to do anything :)
						if((oldPieceRank >= attackingPieceRank) != (newPieceRank >= attackingPieceRank)) {
							squaresNeedingMoveRecalculation.insert(i);
						}
						return;
					}
					// NOTE: Everything above this line is correct. If I insert this squre into `squaresNeedingMoveRecalculation`, it will function exactly as without this optimization. Therefore all issues must be below this line but still inside this function.
					
					if(oldPieceOwner == pieceOwner) {
						// If a range-capturing piece lands on a piece from the same team, moves for regular pieces (i.e. pieces which don't range-capture and hence don't consider rank) don't change at all.
						// std::cout << std::format("At ({}, {}), {} was replaced by {}, both owned by player {}. Technically: {}, {}", x, y, PieceTable[oldPiece.getSpecies()].name, PieceTable[piece.getSpecies()].name, oldPieceOwner + 1, std::to_string(oldPiece), std::to_string(piece)) << std::endl;
						return;
					}
					
					uint8_t attackingPieceOwner = attackingPiece.getOwner();
					uint32_t move = createMove(attackingPos, pos);
					auto &moves = movesPerSquarePerPlayer[attackingPieceOwner][i];
					if(attackingPieceOwner == pieceOwner) {
						// This implies attackingPieceOwner != oldPieceOwner, and hence there previously existed a valid move to this location. However since it is being replaced by a piece from the same team, it is no longer a valid move location and the move has to be removed.
						auto it = std::find(moves.begin(), moves.end(), move);
						// if(it == moves.end()) {
						// 	// should NEVER happen
						// 	std::cout << std::format("Piece {} at ({}, {}) doesn't have move to remove, to ({}, {}). Previously was player {}'s {}, now is player {}'s {}", PieceTable[attackingPiece.getSpecies()].name, attackingPos.x, attackingPos.y, pos.x, pos.y, oldPiece.getOwner() + 1, PieceTable[oldPiece.getSpecies()].name, piece.getOwner() + 1, PieceTable[piece.getSpecies()].name) << std::endl;
						// 	return;
						// }
						if(it != moves.end()) moves.erase(it);
					} else {
						// Here it means that there wasn't a valid move to this location, but now that an enemy piece is here, it can now move to this location. Hence a move must be added.
						// if(std::find(moves.begin(), moves.end(), move) != moves.end()) {
						// 	std::cout << "Already has move" << std::endl;
						// 	return;
						// }
						moves.push_back(move);
					}
				});
			}
		} else if(regenerateMoves) {
			squaresNeedingMoveRecalculation.insert(pos);
			squaresNeedingMoveRecalculation |= bidirectionalAttackMap.getReverseAttacks(pos);
		}
		// handle promotion here
		if(piece.canPromote() && piece.isInPromotionZone(pos.y)) {
			PieceSpecies::Type promotedSpecies = PieceTable[piece.getSpecies()].promotion;
			if(promotedSpecies) {
				piece = Piece::create(promotedSpecies, 0, pieceOwner);
			}
		}
		nnueApplySquare(nnueAcc, pos, oldPiece, piece);
		board[pos.toIndex()] = piece;
		absEval += evalPiece(piece, pos) * (pieceOwner? -1 : 1);
		if(piece.isRoyal()) {
			royalsLeft[pieceOwner]++;
		}
		hash ^= ZobristHashes::getHash(piece, pos);
		occupancyBitset.insert(pos);
		playerOccupancyBitsets[pieceOwner].insert(pos);
	}
	void clearSquare(Vec2 pos, bool regenerateMoves = true, bool saveToUndoStack = false) {
		Piece oldPiece = getSquare(pos);
		if(oldPiece) {
			if(saveToUndoStack) {
				UndoSquare undoSquare = UndoSquare{ pos, oldPiece };
				undoStack.back().push_back(undoSquare);
			}
			uint8_t oldPieceOwner = oldPiece.getOwner();
			absEval -= evalPiece(oldPiece, pos) * (oldPieceOwner? -1 : 1);
			if(oldPiece.isRoyal()) {
				royalsLeft[oldPieceOwner]--;
			}
			nnueApplySquare(nnueAcc, pos, oldPiece, Piece{ 0 });
			board[pos.toIndex()] = Piece{ 0 };
			occupancyBitset.erase(pos);
			playerOccupancyBitsets[oldPieceOwner].erase(pos);
			if(regenerateMoves) {
				squaresNeedingMoveRecalculation.insert(pos);
				squaresNeedingMoveRecalculation |= bidirectionalAttackMap.getReverseAttacks(pos);
			}
			hash ^= ZobristHashes::getHash(oldPiece, pos);
		}
	}
public:
	// Incremental NNUE accumulators, one per side's perspective.
	std::array<int32_t, NNUE_HIDDEN> nnueAcc[2]{};
	uint16_t moveCounter = 0;
	uint8_t currentPlayer = 0;
	std::array<int8_t, 2> royalsLeft{};
	// this could be made unsigned, but we'll be converting it to signed all the time
	eval_t absEval = 0;
	hash_t hash = 0;
	uint16_t age = 0;
	
	GameState() {
		// random guess at an upper bound for how many moves will go between captures. regardless it won't affect memory much at all.
		positionHashHistory.reserve(50);
	}
	
	std::string toString() const {
		std::ostringstream oss;
		oss << "Player: " << static_cast<int>(currentPlayer) << "\nBoard: [";
		for(size_t i = 0; i < 1296; i++) {
			oss << board[i];
			if(i != 1295) oss << ", ";
		}
		oss << "]\nZobrist hash: " << hash;
		return oss.str();
	}
	eval_t eval() const {
		if(nnueEnabled) return nnueEvaluate(*this);
		if(currentPlayer) {
			return absEval * -1;
		}
		return absEval;
	}
	// Checks if there is a draw (by repetition), by checking if the most current game state hash is repeated 3 times earlier.
	bool isDraw() const {
		// not 3 like in Western chess
		uint8_t repetitionsToDraw = 4;
		if(positionHashHistorySize < repetitionsToDraw * 2 - 1) {
			return false;
		}
		for(int i = positionHashHistorySize - 3; i >= 0; i -= 2) {
			if(positionHashHistory[i] == hash && !--repetitionsToDraw) {
				return true;
			}
		}
		return false;
	}
	
	inline constexpr Piece getSquare(Vec2 pos) const {
		return board[pos.toIndex()];
	}
	inline constexpr bool playerHasPieceAtSquare(uint8_t player, Vec2 pos) const {
		return playerOccupancyBitsets[player].contains(pos);
	}
	void makeMove(uint32_t move, bool regenerateMoves = true, bool saveState = false) {
		if(saveState) {
			undoStack.push_back(StaticVector<UndoSquare, 36>{});
		}
		// move layout:
		// 6 bits: src x, 6 bits: src y
		// 6 bits: dst x, 6 bits: dst y
		// for range capturing pieces, 1 bit extra: capture all
		// for lion-like pieces, extra 1 bit: does middle step, extra 2 bits: middle step x offset, extra 2 bits: middle step y offset
		
		Vec2 srcPos = getMoveSrcPos(move);
		auto [srcX, srcY] = srcPos;
		Piece piece = getSquare(srcPos);
		Vec2 destPos = getMoveDestPos(move);
		auto [destX, destY] = destPos;
		uint8_t pieceOwner = piece.getOwner();
		bool middleStepShouldPromote = false;
		bool ageShouldChange = false;
		if(doesMoveRangeCapture(move)) {
			int8_t dirX = sign(destX - srcX);
			int8_t dirY = sign(destY - srcY);
			int8_t x = srcX + dirX;
			int8_t y = srcY + dirY;
			while(x != destX || y != destY) {
				if(!saveState && !ageShouldChange && occupancyBitset.contains(Vec2{ x, y })) {
					ageShouldChange = true;
				}
				clearSquare(Vec2{ x, y }, regenerateMoves, saveState);
				x += dirX;
				y += dirY;
			}
		} else if(doesMoveHaveMiddleStep(move)) {
			// std::cout << "log Does middle step: " << std::to_string(move) << ", " << stringifyMove(move) << std::endl;
			Vec2 middleStep = getMoveMiddleStep(move);
			Vec2 middleStepPos = srcPos + middleStep;
			clearSquare(middleStepPos, regenerateMoves, saveState);
			if(!saveState && occupancyBitset.contains(middleStepPos)) {
				ageShouldChange = true;
			}
			middleStepShouldPromote = inPromotionZone(pieceOwner, middleStepPos.y);
		}
		
		bool shouldPromote = middleStepShouldPromote || inPromotionZone(pieceOwner, destY);
		if(shouldPromote && piece.canPromote()) {
			piece = Piece::create(PieceTable[piece.getSpecies()].promotion, 0, pieceOwner);
			if(!saveState) {
				ageShouldChange = true;
			}
		}
		
		// std::cout << std::format("Moving piece {} from ({}, {}) to ({}, {}); capturing {}", PieceTable[piece.getSpecies()].name, srcX, srcY, destX, destY, PieceTable[getSquare(destX, destY).getSpecies()].name) << std::endl;
		if(srcPos != destPos) {
			clearSquare(srcPos, regenerateMoves, saveState);
		}
		if(!saveState && !ageShouldChange && occupancyBitset.contains(destPos)) {
			ageShouldChange = true;
		}
		setSquare(destPos, piece, regenerateMoves, saveState);
		currentPlayer = 1 - currentPlayer;
		hash = ~hash;
		if(regenerateMoves) {
			generateMoves();
		}
		// captures are irreversible moves and hence the "age" of the game must be incremented
		if(ageShouldChange) {
			age++;
			positionHashHistory.clear();
			positionHashHistorySize = 0;
		}
		positionHashHistory.push_back(hash);
		positionHashHistorySize++;
		
		if(!saveState) {
			moveCounter++;
		}
	}
	void unmakeMove(bool regenerateMoves = true) {
		StaticVector<UndoSquare, 36> &undoSquares = undoStack.back();
		for(const UndoSquare &undoSquare : undoSquares) {
			if(undoSquare.oldPiece) {
				setSquare(undoSquare.pos, undoSquare.oldPiece, regenerateMoves);
			} else {
				clearSquare(undoSquare.pos, regenerateMoves);
			}
		}
		undoStack.pop_back();
		if(regenerateMoves) {
			generateMoves();
		}
		currentPlayer = 1 - currentPlayer;
		hash = ~hash;
		positionHashHistory.pop_back();
		positionHashHistorySize--;
	}
	
	template <bool slideIsRangeCapturing, std::invocable<Vec2> F, std::invocable<Vec2> J>
	void generateSlideMoves(Vec2 src, Slide slide, uint8_t pieceOwner, uint8_t pieceRank, F &&insertIntoAttackingSquares, J &&insertIntoMoveLocations) {
		Vec2 slideDir = movementDirToBoardDir(slide.dir, pieceOwner);
		uint8_t distToEdgeOfBoard = std::min(slideDir.x? slideDir.x > 0? (35 - src.x) / slideDir.x : -src.x / slideDir.x : 35, slideDir.y? slideDir.y > 0? (35 - src.y) / slideDir.y : -src.y / slideDir.y : 35);
		uint8_t maxDist = std::min(slide.range, distToEdgeOfBoard);
		Vec2 target = src;
		if constexpr(slideIsRangeCapturing) {
			for(uint8_t dist = 0; dist < maxDist; dist++) {
				target += slideDir;
				insertIntoAttackingSquares(target);
				if(occupancyBitset.contains(target)) {
					bool isBlocked = getSquare(target).getRank() >= pieceRank;
					if(isBlocked) {
						break;
					}
				}
				insertIntoMoveLocations(target);
			}
		} else {
			for(uint8_t dist = 0; dist < maxDist; dist++) {
				target += slideDir;
				insertIntoAttackingSquares(target);
				if(occupancyBitset.contains(target)) {
					bool isBlocked = playerOccupancyBitsets[pieceOwner].contains(target);
					if(!isBlocked) {
						insertIntoMoveLocations(target);
					}
					break;
				} else {
					insertIntoMoveLocations(target);
				}
			}
		}
	}
	template <std::invocable<Vec2> F, std::invocable<Vec2> J>
	void generateJumpMoves(Vec2 src, Vec2 jump, uint8_t pieceOwner, F &&insertIntoAttackingSquares, J &&insertIntoMoveLocations, Vec2 definitelyEmptyLocation = { -1, -1 }) {
		Vec2 target = src + movementDirToBoardDir(jump, pieceOwner);
		if(isPosWithinBounds(target)) {
			insertIntoAttackingSquares(target);
			if(!playerOccupancyBitsets[pieceOwner].contains(target) || target == definitelyEmptyLocation) {
				insertIntoMoveLocations(target);
			}
		}
	}
	template <std::invocable<Vec2> F, std::invocable<Vec2> J>
	void generateTripleSlashedArrowMoves(Vec2 src, Vec2 tripleSlashedArrowDir, uint8_t pieceOwner, F &&insertIntoAttackingSquares, J &&insertIntoMoveLocations) {
		Vec2 dir = movementDirToBoardDir(tripleSlashedArrowDir, pieceOwner);
		uint8_t jumpsRemaining = 4; // it will be decremented first before being checked, so this will make it trigger on the fourth jump
		uint8_t distToEdgeOfBoard = std::min(dir.x? dir.x > 0? 35 - src.x : src.x : 35, dir.y? dir.y > 0? 35 - src.y : src.y : 35);
		Vec2 target = src;
		for(uint8_t dist = 0; dist < distToEdgeOfBoard; dist++) {
			target += dir;
			insertIntoAttackingSquares(target);
			if(occupancyBitset.contains(target)) {
				bool isBlocked = playerOccupancyBitsets[pieceOwner].contains(target);
				if(!isBlocked) {
					insertIntoMoveLocations(target);
				}
				if(!--jumpsRemaining) {
					break;
				}
			} else {
				insertIntoMoveLocations(target);
			}
		}
	}
	void generateMoves() {
		squaresNeedingMoveRecalculation.forEachAndClear([this](size_t srcI) {
			movesPerSquarePerPlayer[0][srcI].clear();
			movesPerSquarePerPlayer[1][srcI].clear();
			Vec2 src = Vec2::fromIndex(srcI);
			Piece piece = getSquare(src);
			uint8_t pieceOwner = piece.getOwner();
			bool pieceIsRangeCapturing = isRangeCapturingPiece(piece.getSpecies());
			uint8_t pieceRank = piece.getRank();
			if(piece) {
				const Movements &movements = PieceTable[piece.getSpecies()].movements;
				BoardPosBitset attackingSquares;
				BoardPosBitset validMoveLocations;
				BoardPosBitset rangeCapturingMoveLocations;
				for(const Slide &slide : movements.slides) {
					bool slideIsRangeCapturing = pieceIsRangeCapturing && slide.range == 35;
					if(slideIsRangeCapturing) {
						generateSlideMoves<true>(src, slide, pieceOwner, pieceRank, [&](Vec2 pos) {
							attackingSquares.insert(pos);
						}, [&](Vec2 pos) {
							rangeCapturingMoveLocations.insert(pos);
						});
					} else {
						generateSlideMoves<false>(src, slide, pieceOwner, pieceRank, [&](Vec2 pos) {
							attackingSquares.insert(pos);
						}, [&](Vec2 pos) {
							validMoveLocations.insert(pos);
						});
					}
				}
				for(const Vec2 &jump : movements.jumps) {
					// arghh lambdas are so janky
					generateJumpMoves(src, jump, pieceOwner, [&](Vec2 pos) {
						attackingSquares.insert(pos);
					}, [&](Vec2 pos) {
						validMoveLocations.insert(pos);
					});
				}
				for(const Vec2 &tripleSlashedArrowDir : movements.tripleSlashedArrowDirs) {
					generateTripleSlashedArrowMoves(src, tripleSlashedArrowDir, pieceOwner, [&](Vec2 pos) {
						attackingSquares.insert(pos);
					}, [&](Vec2 pos) {
						validMoveLocations.insert(pos);
					});
				}
				for(const CompoundMove &compoundMove : movements.compoundMoves) {
					std::vector<Vec2> step2StartPositions;
					for(const Slide &slide : compoundMove.firstStep.slides) {
						generateSlideMoves<false>(src, slide, pieceOwner, pieceRank, [&](Vec2 pos) {
							attackingSquares.insert(pos);
						}, [&](Vec2 pos) {
							validMoveLocations.insert(pos);
							if(!occupancyBitset.contains(pos)) {
								step2StartPositions.push_back(pos);
							}
						});
					}
					for(const Vec2 &jump : compoundMove.firstStep.jumps) {
						// arghh lambdas are so janky
						generateJumpMoves(src, jump, pieceOwner, [&](Vec2 pos) {
							attackingSquares.insert(pos);
						}, [&](Vec2 pos) {
							validMoveLocations.insert(pos);
							// lion-like pieces (and the free eagle) can capture on the first step then move again. it's always a jump.
							if(compoundMove.firstStep.canContinueAfterCapture || !occupancyBitset.contains(pos)) {
								step2StartPositions.push_back(pos);
							}
						});
					}
					
					for(const Vec2 &step2StartPos : step2StartPositions) {
						for(const Slide &slide : compoundMove.secondStep.slides) {
							generateSlideMoves<false>(step2StartPos, slide, pieceOwner, pieceRank, [&](Vec2 pos) {
								attackingSquares.insert(pos);
							}, [&](Vec2 pos) {
								validMoveLocations.insert(pos);
							});
						}
						BoardPosBitset moveWithMiddleStepPositions;
						for(const Vec2 &jump : compoundMove.secondStep.jumps) {
							generateJumpMoves(step2StartPos, jump, pieceOwner, [&](Vec2 pos) {
								attackingSquares.insert(pos);
							}, [&](Vec2 pos) {
								if(compoundMove.firstStep.canContinueAfterCapture) {
									moveWithMiddleStepPositions.insert(pos);
								} else {
									validMoveLocations.insert(pos);
								}
							}, src);
						}
						moveWithMiddleStepPositions.transformInto(movesPerSquarePerPlayer[pieceOwner][srcI], [&](Vec2 target) {
							return createMove(src, target, false, true, step2StartPos - src);
						});
					}
				}
				
				bidirectionalAttackMap.setAttacks(srcI, attackingSquares);
				rangeCapturingMoveLocations.transformInto(movesPerSquarePerPlayer[pieceOwner][srcI], [src](const Vec2 &target) {
					return createMove(src, target, true);
				});
				validMoveLocations.transformInto(movesPerSquarePerPlayer[pieceOwner][srcI], [src](const Vec2 &target) {
					return createMove(src, target);
				});
			} else {
				bidirectionalAttackMap.clearAttacks(srcI);
			}
		});
	}
	std::vector<uint32_t> getAllMovesForPlayer(uint8_t player) {
		size_t totalSpace = 0;
		for(const std::vector<uint32_t> &moves : movesPerSquarePerPlayer[player]) {
			totalSpace += moves.size();
		}
		// std::cout << "log Space for " << totalSpace << " moves"<<std::endl;
		
		std::vector<uint32_t> allMoves;
		allMoves.reserve(totalSpace);
		for(const std::vector<uint32_t> &moves : movesPerSquarePerPlayer[player]) {
			allMoves.insert(allMoves.end(), moves.begin(), moves.end());
		}
		
		return allMoves;
	}
	
	std::string toTsfen() {
		std::string tsfen = "";
		for(int8_t y = 0; y < 36; y++) {
			for(int8_t x = 0; x < 36; x++) {
				Piece piece = getSquare(Vec2{ x, y });
				if(piece) {
					std::string pieceName = PieceTable[piece.getSpecies()].name;
					tsfen += piece.getOwner()? pieceName : lowercaseString(pieceName);
				} else {
					tsfen += "1";
				}
				if(x < 35) {
					tsfen += ",";
				}
			}
			if(y < 35) {
				tsfen += "/";
			}
		}
		tsfen += " " + std::to_string(moveCounter);
		return tsfen;
	}
	void logTsfen() {
		std::cout << "log TSFEN: " << toTsfen() << std::endl;
	}
	
	static GameState fromTsfen(std::string_view tsfen) {
		auto fields = splitStringView(tsfen, ' ');
		GameState gameState;
		
		auto rows = splitStringView(fields[0], '/');
		int8_t y = 0;
		for(auto row : rows) {
			int8_t x = 0;
			auto cells = splitStringView(row, ',');
			for(auto cell : cells) {
				if(isNumber(cell)) {
					// empty spaces
					int emptySquares = stringViewToNum<uint8_t>(cell);
					x += emptySquares;
					continue;
				}
				std::string pieceSpecies;
				size_t i = 0;
				while(i < cell.size() && isLetter(cell[i])) {
					pieceSpecies += cell[i++];
				}
				int count = 1;
				if(i < cell.size()) {
					count = stringViewToNum<uint8_t>(cell.substr(i));
				}
				bool isSecondPlayer = isUppercaseLetter(pieceSpecies[0]);
				pieceSpecies = capitaliseString(pieceSpecies);
				for(int j = 0; j < count; j++) {
					gameState.setSquare(Vec2{ x++, y }, Piece::create(pieceSpecies, true, isSecondPlayer));
				}
			}
			y++;
		}
		uint16_t moveCounter = stringViewToNum<uint16_t>(fields[1]);
		gameState.moveCounter = moveCounter;
		gameState.currentPlayer = moveCounter % 2;
		gameState.generateMoves();
		nnueReset(gameState);
		
		return gameState;
	}
};

void nnueReset(GameState &gameState) {
	for(auto &accumulator : gameState.nnueAcc) accumulator.fill(0);
	if(!nnueEnabled) return;
	for(int8_t y = 0; y < 36; y++) {
		for(int8_t x = 0; x < 36; x++) {
			Vec2 pos{ x, y };
			Piece piece = gameState.getSquare(pos);
			if(piece) nnueApplySquare(gameState.nnueAcc, pos, Piece{ 0 }, piece);
		}
	}
}

eval_t nnueEvaluate(const GameState &gameState) {
	const auto &accumulator = gameState.nnueAcc[gameState.currentPlayer];
	int64_t total = 0;
	for(size_t j = 0; j < NNUE_HIDDEN; j++) {
		int64_t value = accumulator[j] + nnueNet.bias[j];
		// Leaky ReLU keeps dead neurons trainable (factor 1/4 in fixed point).
		int64_t activated = value > 0? value : value / 4;
		total += activated * nnueNet.w2[j];
	}
	return static_cast<eval_t>(total * 1000 / (NNUE_QUANT * NNUE_QUANT));
}

inline constexpr std::string_view INITIAL_TSFEN = {
	#include "initialTsfen.inc"
};
inline GameState initialGameState = GameState::fromTsfen(INITIAL_TSFEN);

Vec2 parseBoardPos(std::string boardPos) {
	int8_t file = isNumber(boardPos.at(1))? (boardPos.at(0) - '0') * 10 + (boardPos.at(1) - '0') : boardPos.at(0) - '0';
	int8_t x = 36 - file;
	std::string rank = boardPos.substr(1 + isNumber(boardPos.at(1)));
	int8_t y = rank.at(0) - 'a' + (rank.length() > 1) * 26;
	return { x, y };
}
uint32_t parseMove(GameState &gameState, std::vector<std::string> arguments) {
	auto srcPos = parseBoardPos(arguments[1]);
	auto destPos = parseBoardPos(arguments[2]);
	Piece movingPiece = gameState.getSquare(srcPos);
	bool isRangeCapturingMove = false;
	if(isRangeCapturingPiece(movingPiece.getSpecies())) {
		auto &slides = PieceTable[movingPiece.getSpecies()].movements.slides;
		Vec2 deltaPos = destPos - srcPos;
		Vec2 slideDir = { sign(deltaPos.x), sign(deltaPos.y) };
		for(const auto &slide : slides) {
			if(slide.range == 35 && movementDirToBoardDir(slide.dir, movingPiece.getOwner()) == slideDir) {
				isRangeCapturingMove = true;
			}
		}
	}
	bool didMiddleStep = false;
	Vec2 middleStepPos = { 0, 0 };
	// each "opmove" command will have at least 5 arguments: "opmove [src] [dest] [time] [optime]" so more than 5 means there's a middle step
	if(arguments.size() > 5) {
		// must be a lion-like piece
		didMiddleStep = true;
		std::cout << "log LION STEP HAHHAHAHAHA" << std::endl;
		Vec2 stepPos = parseBoardPos(arguments[3]);
		middleStepPos = stepPos - srcPos;
	}
	return createMove(srcPos, destPos, isRangeCapturingMove, didMiddleStep, middleStepPos);
}

// Split a compact USI move ("19aa19x" or "19aa19x19bb") into board positions.
std::vector<std::string> splitUsiMove(std::string_view token) {
	std::vector<std::string> parts;
	size_t i = 0;
	while(i < token.size()) {
		size_t start = i;
		while(i < token.size() && isNumber(token[i])) i++;
		while(i < token.size() && isLetter(token[i])) i++;
		if(i == start) break;
		parts.emplace_back(token.substr(start, i - start));
	}
	return parts;
}

struct SearchResult {
	uint32_t bestMove = 0;
	eval_t score = 0;
	uint64_t nodes = 0;
	depth_t depth = 0;
};
SearchResult findBestMoveThreads(GameState &gameState, depth_t maxDepth, float timeToMove, unsigned threads);
extern unsigned searchThreadCount;
extern std::atomic<bool> *searchStopFlag;

bool handleUsiCommand(const std::string &line, GameState &gameState) {
	std::vector<std::string> args = splitString(line, ' ');
	std::string command = getItem(args, 0);

	if(command == "usi") {
		activeProtocol = Protocol::Usi;
		protocolQuit = false;
		std::cout << "id name " << ENGINE_NAME << " " << ENGINE_VERSION << "\n";
		std::cout << "id author " << ENGINE_AUTHOR << "\n";
		std::cout << "option name Threads type spin default 1 min 1 max 64\n";
		std::cout << "option name Hash type spin default 4096 min 1 max 65536\n";
		std::cout << "usiok\n";
		return true;
	}
	if(command == "isready") {
		std::cout << "readyok\n";
		return true;
	}
	if(command == "setoption") {
		std::string name, value;
		for(size_t i = 1; i < args.size(); i++) {
			if(args[i] == "name") {
				for(size_t j = i + 1; j < args.size() && args[j] != "value"; j++) name += (name.empty()? "" : " ") + args[j];
			} else if(args[i] == "value") {
				for(size_t j = i + 1; j < args.size(); j++) value += (value.empty()? "" : " ") + args[j];
			}
		}
		if(name == "Threads") {
			searchThreadCount = std::max(1u, static_cast<unsigned>(std::stoi(value)));
		}
		return true;
	}
	if(command == "ucinewgame") {
		gameState = initialGameState;
		nnueReset(gameState);
		transpositionTable.clear();
		return true;
	}
	if(command == "position") {
		std::string mode = getItem(args, 1);
		size_t moveIndex = args.size();
		if(mode == "startpos") {
			gameState = initialGameState;
			nnueReset(gameState);
			moveIndex = 2;
		} else if(mode == "tsfen") {
			std::string tsfen;
			for(size_t j = 2; j < args.size() && args[j] != "moves"; j++) tsfen += (j > 2? " " : "") + args[j];
			gameState = GameState::fromTsfen(tsfen);
			for(size_t j = 2; j < args.size(); j++) {
				if(args[j] == "moves") { moveIndex = j + 1; break; }
			}
		} else {
			return true;
		}
		if(moveIndex < args.size() && args[moveIndex] == "moves") {
			for(size_t j = moveIndex + 1; j < args.size(); j++) {
				std::vector<std::string> parts = splitUsiMove(args[j]);
				if(parts.size() < 2) continue;
				std::vector<std::string> moveArgs{ "move", parts[0], parts[1], "0", "0" };
				if(parts.size() > 2) moveArgs.push_back(parts[2]);
				gameState.makeMove(parseMove(gameState, moveArgs));
			}
		}
		return true;
	}
	if(command == "go") {
		depth_t depth = MAX_DEPTH;
		float timeToMove = std::numeric_limits<float>::infinity();
		for(size_t i = 1; i < args.size(); i++) {
			if(args[i] == "depth" && i + 1 < args.size()) {
				depth = std::min(MAX_DEPTH, static_cast<depth_t>(std::stoi(args[++i])));
			} else if(args[i] == "movetime" && i + 1 < args.size()) {
				timeToMove = std::stof(args[++i]) / 1000.0f;
			} else if(args[i] == "infinite") {
				depth = MAX_DEPTH;
			}
		}
		SearchResult result = findBestMoveThreads(gameState, depth, timeToMove, searchThreadCount);
		std::cout << std::format("info depth {} score cp {} nodes {}", result.depth, result.score, result.nodes) << "\n";
		std::cout << "bestmove " << stringifyMoveUsi(result.bestMove) << "\n";
		return true;
	}
	if(command == "stop") {
		if(searchStopFlag) searchStopFlag->store(true, std::memory_order_relaxed);
		return true;
	}
	if(command == "quit") {
		protocolQuit = true;
		return true;
	}
	if(command == "nnue") {
		std::string sub = getItem(args, 1);
		if(sub == "eval") {
			std::cout << "info score cp " << gameState.eval() << "\n";
		} else if(sub == "on") {
			nnueEnabled = nnueNet.loaded;
			if(nnueEnabled) nnueReset(gameState);
		} else if(sub == "off") {
			nnueEnabled = false;
		} else if(sub == "load") {
			if(nnueNet.load(getItem(args, 2))) {
				nnueEnabled = true;
				nnueReset(gameState);
			}
		}
		return true;
	}
	if(command == "d") {
		gameState.logTsfen();
		return true;
	}
	return false;
}

uint64_t totalNodesSearched = 0;
thread_local uint32_t nodesSearched = 0;
// Set while a Lazy SMP search is running so workers can stop cooperatively.
std::atomic<bool> *searchStopFlag = nullptr;

// A move is "tactical" if it captures something or promotes. Quiescence search
// only considers these so the horizon effect is reduced without exploring the
// full move tree at the leaf.
bool isTacticalMove(const GameState &gameState, uint32_t move) {
	if(doesMoveRangeCapture(move)) return true;
	Vec2 src = getMoveSrcPos(move);
	Vec2 dest = getMoveDestPos(move);
	Piece victim = gameState.getSquare(dest);
	if(victim && victim.getOwner() != gameState.currentPlayer) return true;
	Piece moving = gameState.getSquare(src);
	if(moving && moving.canPromote()) {
		if(moving.isInPromotionZone(dest.y)) return true;
		if(doesMoveHaveMiddleStep(move)) {
			Vec2 middle = src + getMoveMiddleStep(move);
			if(moving.isInPromotionZone(middle.y)) return true;
		}
	}
	return false;
}

// Most Valuable Victim / Least Valuable Attacker for capture ordering.
eval_t captureScore(const GameState &gameState, uint32_t move) {
	if(doesMoveRangeCapture(move)) return 100000000;
	Vec2 dest = getMoveDestPos(move);
	Piece victim = gameState.getSquare(dest);
	eval_t victimValue = victim? basePieceValues[victim.getSpecies()] : 0;
	Piece attacker = gameState.getSquare(getMoveSrcPos(move));
	eval_t attackerValue = attacker? basePieceValues[attacker.getSpecies()] : 0;
	return victimValue * 16 - attackerValue;
}

void decayHistory() {
	for(auto &row : historyTable) {
		for(int32_t &value : row) value /= 2;
	}
}

int32_t scoreMove(const GameState &gameState, uint32_t move, uint32_t ttMove, depth_t depth, bool hasTtMove) {
	if(hasTtMove && move == ttMove) return 1000000000;
	if(isTacticalMove(gameState, move)) return 100000000 + captureScore(gameState, move);
	if(move == killerMoves[0][depth]) return 90000000;
	if(move == killerMoves[1][depth]) return 80000000;
	return historyTable[getMoveSrcPos(move).toIndex()][getMoveDestPos(move).toIndex()];
}

eval_t quiescence(GameState &gameState, eval_t alpha, eval_t beta, depth_t qdepth) {
	nodesSearched++;
	if(gameState.royalsLeft[gameState.currentPlayer] == 0) return -MAX_EVAL;
	if(gameState.isDraw()) return 0;

	eval_t standPat = gameState.eval();
	if(standPat >= beta) return standPat;
	if(standPat > alpha) alpha = standPat;
	if(qdepth == 0) return standPat;

	std::vector<uint32_t> moves = gameState.getAllMovesForPlayer(gameState.currentPlayer);
	std::vector<uint32_t> tacticalMoves;
	tacticalMoves.reserve(moves.size());
	for(uint32_t move : moves) {
		if(!isTacticalMove(gameState, move)) continue;
		// Delta pruning: a capture that cannot possibly raise alpha is skipped.
		eval_t gain = captureScore(gameState, move) / 16;
		if(standPat + gain + 200 < alpha) continue;
		tacticalMoves.push_back(move);
	}
	std::sort(tacticalMoves.begin(), tacticalMoves.end(), [&](uint32_t a, uint32_t b) {
		return captureScore(gameState, a) > captureScore(gameState, b);
	});
	if(tacticalMoves.size() > MAX_QUIET_MOVES) tacticalMoves.resize(MAX_QUIET_MOVES);

	bool regenerateMoves = qdepth > 1;
	for(uint32_t move : tacticalMoves) {
		gameState.makeMove(move, regenerateMoves, true);
		eval_t score = -quiescence(gameState, -beta, -alpha, qdepth - 1);
		gameState.unmakeMove(regenerateMoves);
		if(score >= beta) return score;
		if(score > alpha) alpha = score;
	}
	return alpha;
}

eval_t search(GameState &gameState, eval_t alpha, eval_t beta, depth_t depth) {
	nodesSearched++;
	// checking royal pieces only needs to be done for the current player - no point checking the player who just moved
	if(gameState.royalsLeft[gameState.currentPlayer] == 0) {
		return -MAX_EVAL;
	}
	if(depth == 0) {
		return quiescence(gameState, alpha, beta, MAX_QUIET_DEPTH);
	}
	if(gameState.isDraw()) {
		return 0;
	}
	auto ttEntry = transpositionTable.get(gameState.hash);
	// Full-hash verification (not just the index bits) makes false collisions
	// negligible. Draws are handled before this point, so a bound is safe here.
	if(ttEntry && ttEntry->depth >= depth) {
		eval_t ttEval = ttEntry->eval;
		if(ttEntry->nodeType == NodeType::EXACT ||
			(ttEntry->nodeType == NodeType::LOWER_BOUND && ttEval >= beta) ||
			(ttEntry->nodeType == NodeType::UPPER_BOUND && ttEval <= alpha)) {
			return ttEval;
		}
	}
	std::vector<uint32_t> moves = gameState.getAllMovesForPlayer(gameState.currentPlayer);
	// std::cout << "log Found " << moves.size() << " moves" << std::endl;
	bool hasTtMove = ttEntry.has_value();
	uint32_t ttMove = hasTtMove? ttEntry->bestMove : 0;
	std::sort(moves.begin(), moves.end(), [&](uint32_t a, uint32_t b) {
		return scoreMove(gameState, a, ttMove, depth, hasTtMove) > scoreMove(gameState, b, ttMove, depth, hasTtMove);
	});
	
	eval_t originalAlpha = alpha;
	// Must have -1 at the end so even if all moves lead to loss (and hence the best is -MAX_EVAL), it will store a move rather than nothing at all.
	eval_t bestScore = -MAX_EVAL - 1;
	uint32_t bestMove = 0;
	bool foundPvNode = 0;
	bool regenerateMoves = depth > 1;
	for(uint32_t move : moves) {
		if(searchStopFlag && (nodesSearched & 1023) == 0 && searchStopFlag->load(std::memory_order_relaxed)) break;
		gameState.makeMove(move, regenerateMoves, true);
		eval_t score;
		if(!foundPvNode) {
			score = -search(gameState, -beta, -alpha, depth - 1);
		} else {
			score = -search(gameState, -alpha - 1, -alpha, depth - 1);
			if(score > alpha && score < beta) {
				score = -search(gameState, -beta, -alpha, depth - 1);
			}
		}
		gameState.unmakeMove(regenerateMoves);
		if(score > bestScore) {
			bestScore = score;
			bestMove = move;
			if(bestScore > alpha) {
				alpha = bestScore;
				if(alpha >= beta) {
					if(bestMove != killerMoves[0][depth]) {
						killerMoves[1][depth] = killerMoves[0][depth];
						killerMoves[0][depth] = bestMove;
					}
					if(!isTacticalMove(gameState, bestMove)) {
						int32_t bonus = depth * depth;
						int32_t &historyScore = historyTable[getMoveSrcPos(bestMove).toIndex()][getMoveDestPos(bestMove).toIndex()];
						if(historyScore > HISTORY_MAX - bonus) decayHistory();
						historyScore += bonus;
					}
					break;
				}
				foundPvNode = true;
			}
		}
	}
	NodeType nodeType = bestScore <= originalAlpha? NodeType::UPPER_BOUND : bestScore >= beta? NodeType::LOWER_BOUND : NodeType::EXACT;
	transpositionTable.put(gameState.hash, bestMove, depth, gameState.age, bestScore, nodeType);
	return bestScore;
}
uint32_t perft(GameState &gameState, depth_t depth) {
	// checking royal pieces only needs to be done for the current player - no point checking the player who just moved
	if(gameState.royalsLeft[gameState.currentPlayer] == 0) {
		return 1;
	}
	if(depth == 0) {
		return 1;
	}
	if(gameState.isDraw()) {
		return 1;
	}
	uint32_t nodesSearched = 0;
	std::vector<uint32_t> moves = gameState.getAllMovesForPlayer(gameState.currentPlayer);
	bool regenerateMoves = depth > 1;
	for(uint32_t move : moves) {
		gameState.makeMove(move, regenerateMoves, true);
		nodesSearched += perft(gameState, depth - 1);
		gameState.unmakeMove(regenerateMoves);
	}
	return nodesSearched;
}
// WARNING: This will corrupt the transposition table!! Testing purposes only!
uint32_t perftTt(GameState &gameState, depth_t depth) {
	auto ttEntry = transpositionTable.get(gameState.hash);
	if(ttEntry && ttEntry->depth == 19) return ttEntry->bestMove;
	
	if(gameState.royalsLeft[gameState.currentPlayer] == 0) {
		transpositionTable.put(gameState.hash, 1, 19, 0, 0, NodeType::EXACT);
		return 1;
	}
	if(depth == 0) {
		transpositionTable.put(gameState.hash, 1, 19, 0, 0, NodeType::EXACT);
		return 1;
	}
	if(gameState.isDraw()) {
		transpositionTable.put(gameState.hash, 1, 19, 0, 0, NodeType::EXACT);
		return 1;
	}
	uint32_t nodesSearched = 0;
	std::vector<uint32_t> moves = gameState.getAllMovesForPlayer(gameState.currentPlayer);
	bool regenerateMoves = depth > 1;
	for(uint32_t move : moves) {
		gameState.makeMove(move, regenerateMoves, true);
		nodesSearched += perftTt(gameState, depth - 1);
		gameState.unmakeMove(regenerateMoves);
	}
	transpositionTable.put(gameState.hash, nodesSearched, 19, 0, 0, NodeType::EXACT);
	return nodesSearched;
}

uint32_t findBestMove(GameState &gameState, depth_t maxDepth, float timeToMove = std::numeric_limits<float>::infinity()) {
	assert(maxDepth <= MAX_DEPTH);
	using clock = std::chrono::steady_clock;
	auto startTime = clock::now();
	auto stopTime = startTime + std::chrono::duration<float>(timeToMove);
	
	eval_t eval = 0;
	eval_t previousEval = 0;
	constexpr eval_t ASPIRATION_WINDOW = 500;
	for(depth_t depth = 1; depth <= maxDepth; depth++) {
		totalNodesSearched += nodesSearched;
		nodesSearched = 0;
		// Aspiration: search a narrow window around the previous iteration's
		// score. A fail-low/high means the window was wrong, so redo it wide.
		eval_t lower = -MAX_EVAL, upper = MAX_EVAL;
		if(depth > 1 && std::abs(previousEval) < MAX_EVAL / 2) {
			lower = previousEval - ASPIRATION_WINDOW;
			upper = previousEval + ASPIRATION_WINDOW;
		}
		eval = search(gameState, lower, upper, depth);
		if(eval <= lower || eval >= upper) {
			eval = search(gameState, -MAX_EVAL, MAX_EVAL, depth);
		}
		previousEval = eval;
		if(depth == maxDepth) {
			std::cout << "log Score for us after depth " << std::to_string(depth) << " and " << nodesSearched << " nodes: " << eval << std::endl;
		}
		if(clock::now() >= stopTime) {
			break;
		}
	}
	
	auto ttEntry = transpositionTable.get(gameState.hash);
	if(!ttEntry) {
		std::cout << "log Fatal error: No TT entry found for gameState hash " << gameState.hash << std::endl;
		throw std::runtime_error("No TT entry found!!!!!!");
	}
	return ttEntry->bestMove;
}
SearchResult searchWorker(const GameState &root, depth_t maxDepth, float timeToMove,
                          unsigned threadId, std::atomic<bool> &stop,
                          std::atomic<uint64_t> &totalNodes) {
	using clock = std::chrono::steady_clock;
	// Each worker owns its position copy; the transposition table is shared.
	GameState gameState = root;
	auto stopTime = clock::now() + std::chrono::duration<float>(timeToMove);
	eval_t score = 0, previousEval = 0;
	depth_t completedDepth = 0;
	for(depth_t depth = 1; depth <= maxDepth && !stop.load(std::memory_order_relaxed); depth++) {
		uint32_t nodesBefore = nodesSearched;
		// Slightly different aspiration windows diversify workers without
		// changing the tree they search — the classic Lazy SMP trick.
		eval_t window = 500 + static_cast<eval_t>(threadId) * 100;
		eval_t lower = -MAX_EVAL, upper = MAX_EVAL;
		if(depth > 1 && std::abs(previousEval) < MAX_EVAL / 2) {
			lower = previousEval - window;
			upper = previousEval + window;
		}
		score = search(gameState, lower, upper, depth);
		if(score <= lower || score >= upper) score = search(gameState, -MAX_EVAL, MAX_EVAL, depth);
		previousEval = score;
		completedDepth = depth;
		totalNodes.fetch_add(nodesSearched - nodesBefore, std::memory_order_relaxed);
		nodesSearched = nodesBefore;
		if(clock::now() >= stopTime) {
			stop.store(true, std::memory_order_relaxed);
			break;
		}
	}
	auto ttEntry = transpositionTable.get(root.hash);
	return { ttEntry? ttEntry->bestMove : 0, score, 0, completedDepth };
}

SearchResult findBestMoveThreads(GameState &gameState, depth_t maxDepth, float timeToMove, unsigned threads) {
	if(threads <= 1) {
		std::atomic<bool> stop{false};
		std::atomic<uint64_t> totalNodes{0};
		SearchResult result = searchWorker(gameState, maxDepth, timeToMove, 0, stop, totalNodes);
		result.nodes = totalNodes.load(std::memory_order_relaxed);
		return result;
	}
	std::atomic<bool> stop{false};
	std::atomic<uint64_t> totalNodes{0};
	std::vector<SearchResult> results(threads);
	std::vector<std::thread> workers;
	workers.reserve(threads);
	std::atomic<bool> *previousFlag = searchStopFlag;
	searchStopFlag = &stop;
	for(unsigned t = 0; t < threads; t++) {
		workers.emplace_back([&, t]() {
			results[t] = searchWorker(gameState, maxDepth, timeToMove, t, stop, totalNodes);
		});
	}
	for(std::thread &worker : workers) worker.join();
	searchStopFlag = previousFlag;

	uint64_t nodes = totalNodes.load(std::memory_order_relaxed);
	totalNodesSearched += nodes;
	const SearchResult *best = &results[0];
	for(const SearchResult &result : results) {
		if(result.bestMove == 0) continue;
		if(best->bestMove == 0 || result.depth > best->depth ||
			(result.depth == best->depth && result.score > best->score)) best = &result;
	}
	return { best->bestMove, best->score, nodes, best->depth };
}

bool runThreadTest() {
	GameState gameState = initialGameState;
	SearchResult result = findBestMoveThreads(gameState, 2, std::numeric_limits<float>::infinity(), 2);
	bool ok = result.bestMove != 0 && result.depth >= 2 && result.nodes > 0;
	if(ok) {
		std::cout << std::format("PASS Lazy SMP (2 threads, {} nodes)\n", result.nodes);
	} else {
		std::cout << "FAIL Lazy SMP\n";
	}
	return ok;
}

struct NnueSample {
	float target = 0;
	std::vector<std::pair<size_t, int8_t>> features;
};

void nnueCollectFeatures(const GameState &gameState, size_t perspective, std::vector<std::pair<size_t, int8_t>> &out) {
	out.clear();
	for(int8_t y = 0; y < 36; y++) {
		for(int8_t x = 0; x < 36; x++) {
			Vec2 pos{ x, y };
			Piece piece = gameState.getSquare(pos);
			if(!piece) continue;
			size_t feature = perspective == 0
				? nnueFeatureIndex(piece.getSpecies(), pos)
				: nnueMirrorFeatureIndex(piece.getSpecies(), pos);
			bool blackPiece = piece.getOwner() != 0;
			int8_t sign = perspective == 0 ? (blackPiece? -1 : 1) : (blackPiece? 1 : -1);
			out.emplace_back(feature, sign);
		}
	}
}

// Self-play data: labels come from the classical evaluation, so the network
// learns to imitate it at a fraction of the cost.
void nnueGenerate(const std::string &path, unsigned games, unsigned plies, depth_t depth) {
	std::ofstream file(path);
	if(!file) {
		std::cout << "log Cannot write " << path << "\n";
		return;
	}
	bool wasEnabled = nnueEnabled;
	nnueEnabled = false;
	std::vector<std::pair<size_t, int8_t>> features;
	size_t samples = 0;
	for(unsigned game = 0; game < games; game++) {
		GameState gameState = initialGameState;
		for(unsigned ply = 0; ply < plies; ply++) {
			if(gameState.royalsLeft[0] == 0 || gameState.royalsLeft[1] == 0) break;
			eval_t target = gameState.currentPlayer? -gameState.absEval : gameState.absEval;
			nnueCollectFeatures(gameState, gameState.currentPlayer, features);
			file << target / 1000.0f;
			for(const auto &[index, sign] : features) file << ' ' << index << ':' << static_cast<int>(sign);
			file << '\n';
			samples++;
			uint32_t move = findBestMoveThreads(gameState, depth, std::numeric_limits<float>::infinity(), 1).bestMove;
			if(move == 0) break;
			gameState.makeMove(move);
		}
	}
	nnueEnabled = wasEnabled;
	std::cout << std::format("log Wrote {} NNUE samples to {}\n", samples, path);
}

void nnueTrain(const std::string &dataPath, const std::string &outPath, unsigned epochs) {
	std::vector<NnueSample> samples;
	std::ifstream file(dataPath);
	std::string line;
	while(std::getline(file, line)) {
		std::istringstream stream(line);
		NnueSample sample;
		stream >> sample.target;
		std::string token;
		while(stream >> token) {
			size_t colon = token.find(':');
			if(colon == std::string::npos) continue;
			size_t index = std::stoul(token.substr(0, colon));
			int sign = std::stoi(token.substr(colon + 1));
			if(index < NNUE_INPUTS && (sign == 1 || sign == -1)) sample.features.emplace_back(index, static_cast<int8_t>(sign));
		}
		if(!sample.features.empty()) samples.push_back(std::move(sample));
	}
	if(samples.empty()) {
		std::cout << "log No NNUE samples found in " << dataPath << "\n";
		return;
	}

	// Deterministic small initialisation (no external RNG dependency).
	std::vector<float> w1(NNUE_INPUTS * NNUE_HIDDEN);
	std::vector<float> w2(NNUE_HIDDEN);
	std::vector<float> hiddenBias(NNUE_HIDDEN);
	uint32_t seed = 0x9e3779b9;
	auto nextFloat = [&]() {
		seed = seed * 1664525u + 1013904223u;
		return static_cast<float>(static_cast<int32_t>(seed >> 8) % 2000 - 1000) / 100000.0f;
	};
	for(float &weight : w1) weight = nextFloat();
	for(float &weight : w2) weight = nextFloat();
	for(float &value : hiddenBias) value = nextFloat();

	std::array<float, NNUE_HIDDEN> pre{}, activated{};
	const float inputLearningRate = 0.00002f;
	const float outputLearningRate = 0.002f;
	const float inputWeightLimit = 0.5f;
	const float outputWeightLimit = 2.0f;
	for(unsigned epoch = 0; epoch < epochs; epoch++) {
		for(const NnueSample &sample : samples) {
			for(size_t j = 0; j < NNUE_HIDDEN; j++) pre[j] = hiddenBias[j];
			for(const auto &[index, sign] : sample.features) {
				const float *row = &w1[index * NNUE_HIDDEN];
				for(size_t j = 0; j < NNUE_HIDDEN; j++) pre[j] += row[j] * sign;
			}
			float output = 0;
			for(size_t j = 0; j < NNUE_HIDDEN; j++) {
				activated[j] = pre[j] > 0? pre[j] : pre[j] * 0.25f;
				output += w2[j] * activated[j];
			}
			float error = output - sample.target;
			for(size_t j = 0; j < NNUE_HIDDEN; j++) {
				float hiddenGradient = error * (pre[j] > 0? 1.0f : 0.25f);
				w2[j] = std::clamp(w2[j] - outputLearningRate * error * activated[j], -outputWeightLimit, outputWeightLimit);
				hiddenBias[j] = std::clamp(hiddenBias[j] - outputLearningRate * hiddenGradient, -outputWeightLimit, outputWeightLimit);
				for(const auto &[index, sign] : sample.features) {
					float &weight = w1[index * NNUE_HIDDEN + j];
					weight = std::clamp(weight - inputLearningRate * hiddenGradient * sign, -inputWeightLimit, inputWeightLimit);
				}
			}
		}
	}

	NnueNetwork trained;
	auto quantize = [](float value) {
		float scaled = value * NNUE_QUANT;
		scaled = std::clamp(scaled, -32768.0f, 32767.0f);
		return static_cast<int16_t>(std::lround(scaled));
	};
	for(size_t i = 0; i < trained.w1.size(); i++) trained.w1[i] = quantize(w1[i]);
	for(size_t i = 0; i < trained.w2.size(); i++) trained.w2[i] = quantize(w2[i]);
	for(size_t i = 0; i < trained.bias.size(); i++) trained.bias[i] = quantize(hiddenBias[i]);
	trained.loaded = true;
	if(!trained.save(outPath)) {
		std::cout << "log Cannot write " << outPath << "\n";
		return;
	}
	nnueNet = trained;
	nnueEnabled = true;
	std::cout << std::format("log Trained NNUE on {} samples, {} epochs -> {}\n", samples.size(), epochs, outPath);
}

unsigned searchThreadCount = 1;

void outputTtSize() {
	std::cout << "Transposition table size: " << transpositionTable.size << " / " << TRANSPOSITION_TABLE_SIZE << std::endl;
}
void makeBestMove(GameState &gameState) {
	const float timeToMove = timeIncrement + startingTime / ESTIMATED_GAME_LENGTH;
	// std::cout << "log Time to move: " << std::to_string(timeToMove) << " seconds" << std::endl;
	
	uint32_t bestMove = findBestMoveThreads(gameState, MAX_DEPTH, timeToMove, searchThreadCount).bestMove;
	std::cout << "move " << stringifyMove(bestMove) << std::endl;
	gameState.makeMove(bestMove);
	std::cout << "eval " << gameState.absEval << std::endl;
	if(gameState.moveCounter % 100 == 0) {
		std::cout << "log ";
		outputTtSize();
	}
}
struct FunctionTiming {
	uint32_t nodesSearched;
	std::chrono::milliseconds duration;
	std::string nodesPerSecond;
};
template <std::invocable F>
requires std::convertible_to<std::invoke_result_t<F>, uint32_t>
inline FunctionTiming timeFunction(F func) {
	using clock = std::chrono::steady_clock;
	auto start = clock::now();
	uint32_t nodesSearched = func();
	auto end = clock::now();
	auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
	return { nodesSearched, std::chrono::duration_cast<std::chrono::milliseconds>(elapsed), std::format("{} n/s", nodesSearched / (static_cast<float>(elapsed.count()) / 1000000.0f)) };
}

// ── Regression tests and benchmarks ─────────────────────────────────────────
// Golden perft counts are specific to this engine's piece definition set and
// rule interpretation. They are regression guards, not cross-engine truth:
// other Taikyoku Shogi engines use different piece encodings and will differ.
struct PerftGolden {
	depth_t depth;
	uint64_t expected;
};
inline constexpr std::array<PerftGolden, 2> PERFT_GOLDENS = {{
	{ 1, 488 },
	{ 2, 237797 },
}};

bool runSelfTest() {
	bool ok = true;
	GameState gameState = initialGameState;

	for(const PerftGolden &golden : PERFT_GOLDENS) {
		uint64_t nodes = perft(gameState, golden.depth);
		if(nodes == golden.expected) {
			std::cout << std::format("PASS perft({}) = {}\n", golden.depth, nodes);
		} else {
			std::cout << std::format("FAIL perft({}): expected {}, got {}\n", golden.depth, golden.expected, nodes);
			ok = false;
		}
	}

	// apply/undo must restore the exact position, including hash and royals.
	if(gameState.royalsLeft[0] == 2 && gameState.royalsLeft[1] == 2) {
		std::cout << "PASS royal piece counts\n";
	} else {
		std::cout << std::format("FAIL royal piece counts: {}, {}\n", gameState.royalsLeft[0], gameState.royalsLeft[1]);
		ok = false;
	}

	std::string before = gameState.toTsfen();
	hash_t beforeHash = gameState.hash;
	std::vector<uint32_t> moves = gameState.getAllMovesForPlayer(gameState.currentPlayer);
	for(size_t i = 0; i < std::min<size_t>(8, moves.size()); i++) {
		gameState.makeMove(moves[i], true, true);
		gameState.unmakeMove(true);
	}
	if(gameState.toTsfen() == before && gameState.hash == beforeHash) {
		std::cout << "PASS apply/undo round trip\n";
	} else {
		std::cout << "FAIL apply/undo round trip\n";
		ok = false;
	}

	std::cout << (ok ? "SELFTEST PASSED\n" : "SELFTEST FAILED\n");
	return ok;
}

void runBench() {
	GameState gameState = initialGameState;
	std::cout << "Benchmark (initial position)\n";
	for(const PerftGolden &golden : PERFT_GOLDENS) {
		FunctionTiming timing = timeFunction([&]() {
			return perft(gameState, golden.depth);
		});
		std::cout << std::format("perft({}): {} nodes in {} ({})\n", golden.depth, timing.nodesSearched, timing.duration, timing.nodesPerSecond);
	}
	for(depth_t depth = 1; depth <= MAX_DEPTH; depth++) {
		nodesSearched = 0;
		eval_t eval = 0;
		FunctionTiming timing = timeFunction([&]() {
			eval = search(gameState, -MAX_EVAL, MAX_EVAL, depth);
			return nodesSearched;
		});
		std::cout << std::format("search({}): eval {} — {} nodes in {} ({})\n", depth, eval, timing.nodesSearched, timing.duration, timing.nodesPerSecond);
	}
	std::cout << std::format("transposition table: {} / {} entries\n", transpositionTable.size, TRANSPOSITION_TABLE_SIZE);
}

int main(int argc, char **argv) {
	if(argc > 1) {
		std::string_view flag = argv[1];
		if(flag == "--selftest") {
			return (runSelfTest() && runThreadTest()) ? 0 : 1;
		}
		if(flag == "--bench") {
			runBench();
			return 0;
		}
	}
	GameState gameState = initialGameState;
	
	std::string line;
	while(std::getline(std::cin, line)) {
		std::vector<std::string> arguments = splitString(line, ' ');
		if(!arguments.size()) continue;
		std::string command = getItem(arguments, 0);
		if(activeProtocol == Protocol::Usi || command == "usi") {
			if(handleUsiCommand(line, gameState)) {
				if(protocolQuit) break;
				continue;
			}
		}
		// std::cout << atsiInitialised << std::endl;
		if(atsiInitialised) {
			if(command == "opmove") {
				uint32_t opponentMove = parseMove(gameState, arguments);
				gameState.makeMove(opponentMove);
				if(gameState.royalsLeft[0] && gameState.royalsLeft[1]) {
					makeBestMove(gameState);
				}
			} else if(command == "identify") {
				std::cout << "info \"" << ENGINE_NAME << "\" \"" << ENGINE_DESC << "\" \"" << ENGINE_AUTHOR << "\" \"" << ENGINE_VERSION << "\"" << std::endl;
			} else if(command == "time") {
				startingTime = std::stof(getItem(arguments, 1));
				if(arguments.size() >= 3) {
					timeIncrement = std::stof(getItem(arguments, 2));
				} else {
					timeIncrement = 0;
				}
			} else if(command == "player") {
				player = std::stoi(getItem(arguments, 1));
			} else if(command == "startgame") {
				std::string initialPos = textAfter(line, " ");
				using clock = std::chrono::steady_clock;
				auto start = clock::now();
				if(initialPos == "initial") {
					// std::cout << "using initial tsfen!" << std::endl;
					gameState = initialGameState;
				} else {
					// std::cout << "got tsfen: '" << initialPos << "'" << std::endl;
					gameState = GameState::fromTsfen(initialPos);
					// std::cout << "parsed tsfen!" << std::endl;
				}
				nnueReset(gameState);
				auto end = clock::now();
				auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
				// std::cout << "Elapsed: " << elapsed.count() << " µs\n";
				// std::cout << gameState.toString() << std::endl;
				if(player == 0) {
					makeBestMove(gameState);
				}
			} else if(command == "win" || command == "loss" || command == "draw") {
				gameState.logTsfen();
				std::cout << std::format("log Found {} nodes in total", totalNodesSearched) << std::endl;
			} else if(command == "setparam") {
				// parameters not yet implemented, this command should never be received
			} else if(command == "quit") {
				atsiInitialised = false;
			} else if(command == "tsfen") {
				gameState.logTsfen();
			}
		} else {
			if(command == "nnue") {
				std::string sub = getItem(arguments, 1);
				if(sub == "load") {
					std::string path = getItem(arguments, 2);
					if(nnueNet.load(path)) {
						nnueEnabled = true;
						nnueReset(gameState);
						std::cout << "log NNUE loaded from " << path << "\n";
					} else {
						std::cout << "log Failed to load NNUE: " << path << "\n";
					}
				} else if(sub == "verify") {
					std::string path = getItem(arguments, 2);
					NnueNetwork candidate;
					if(candidate.load(path)) {
						int64_t nonzero = 0;
						for(int16_t w : candidate.w1) nonzero += (w != 0);
						for(int16_t w : candidate.w2) nonzero += (w != 0);
						int32_t maxAbs = 0;
						for(int16_t w : candidate.w1) maxAbs = std::max(maxAbs, static_cast<int32_t>(std::abs(w)));
						for(int16_t w : candidate.w2) maxAbs = std::max(maxAbs, static_cast<int32_t>(std::abs(w)));
						std::cout << std::format("log NNUE OK: {} inputs x {} hidden, {} nonzero weights, max |w| = {}\n", NNUE_INPUTS, NNUE_HIDDEN, nonzero, maxAbs);
					} else {
						std::cout << "log NNUE invalid: " << path << "\n";
					}
				} else if(sub == "on") {
					nnueEnabled = nnueNet.loaded;
					if(nnueEnabled) nnueReset(gameState);
				} else if(sub == "off") {
					nnueEnabled = false;
				} else if(sub == "gen") {
					std::string path = getItem(arguments, 2);
					std::string gamesArg = getItem(arguments, 3);
					std::string pliesArg = getItem(arguments, 4);
					std::string depthArg = getItem(arguments, 5);
					unsigned games = gamesArg.empty()? 20 : std::max(1u, static_cast<unsigned>(std::stoi(gamesArg)));
					unsigned plies = pliesArg.empty()? 40 : std::max(1u, static_cast<unsigned>(std::stoi(pliesArg)));
					depth_t depth = depthArg.empty()? 1 : std::min(MAX_DEPTH, static_cast<depth_t>(std::stoi(depthArg)));
					nnueGenerate(path, games, plies, depth);
				} else if(sub == "train") {
					std::string data = getItem(arguments, 2);
					std::string out = getItem(arguments, 3);
					std::string epochsArg = getItem(arguments, 4);
					unsigned epochs = epochsArg.empty()? 3 : std::max(1u, static_cast<unsigned>(std::stoi(epochsArg)));
					nnueTrain(data, out, epochs);
					nnueReset(gameState);
				} else if(sub == "check") {
					if(!nnueNet.loaded) {
						std::cout << "log Load a network first\n";
					} else {
						bool wasEnabled = nnueEnabled;
						nnueEnabled = true;
						GameState probe = initialGameState;
						nnueReset(probe);
						bool ok = true;
						for(int step = 0; step < 12 && ok; step++) {
							std::vector<uint32_t> moves = probe.getAllMovesForPlayer(probe.currentPlayer);
							if(moves.empty()) break;
							probe.makeMove(moves[moves.size() / 2], true, true);
							std::array<int32_t, NNUE_HIDDEN> reference[2]{};
							for(int8_t y = 0; y < 36; y++) {
								for(int8_t x = 0; x < 36; x++) {
									Vec2 pos{ x, y };
									Piece piece = probe.getSquare(pos);
									if(piece) nnueApplySquare(reference, pos, Piece{ 0 }, piece);
								}
							}
							for(int perspective = 0; perspective < 2; perspective++) {
								if(reference[perspective] != probe.nnueAcc[perspective]) ok = false;
							}
						}
						nnueEnabled = wasEnabled;
						std::cout << (ok? "log NNUE incremental check PASSED\n" : "log NNUE incremental check FAILED\n");
					}
				} else if(sub == "eval") {
					int32_t minAcc = INT32_MAX, maxAcc = INT32_MIN;
					for(int32_t value : gameState.nnueAcc[gameState.currentPlayer]) {
						minAcc = std::min(minAcc, value);
						maxAcc = std::max(maxAcc, value);
					}
					int32_t minAct = INT32_MAX, maxAct = INT32_MIN;
					for(size_t j = 0; j < NNUE_HIDDEN; j++) {
						int32_t raw = gameState.nnueAcc[gameState.currentPlayer][j] + nnueNet.bias[j];
						int32_t activated = raw > 0? raw : raw / 4;
						minAct = std::min(minAct, activated);
						maxAct = std::max(maxAct, activated);
					}
					std::cout << std::format("NNUE eval: {} (enabled={}, acc [{}, {}], activated [{}, {}])\n", gameState.eval(), nnueEnabled, minAcc, maxAcc, minAct, maxAct);
				} else {
					std::cout << "nnue load|verify|on|off|gen|train|check|eval\n";
				}
			} else if(command == "atsiinit") {
				std::string version = getItem(arguments, 1);
				if(version == "v0") {
					std::cout << "atsiok" << std::endl;
					atsiInitialised = true;
				} else {
					std::cerr << "Unknown ATSI version: " << version << std::endl;
				}
			} else if(command == "perft") {
				depth_t maxDepth = std::stoi(getItem(arguments, 1));
				if(maxDepth > MAX_PERFT_DEPTH) {
					std::cout << "Depth is greater than MAX_PERFT_DEPTH = " << MAX_PERFT_DEPTH << "; will only go to depth " << MAX_PERFT_DEPTH << std::endl;
					maxDepth = MAX_PERFT_DEPTH;
				}
				for(depth_t depth = 1; depth <= maxDepth; depth++) {
					FunctionTiming timing = timeFunction([&]() {
						return perft(gameState, depth);
					});
					std::cout << std::format("Depth {}: Found {} nodes in {} ({})", depth, timing.nodesSearched, timing.duration, timing.nodesPerSecond) << std::endl;
				}
			} else if(command == "perfttt") {
				depth_t depth = std::stoi(getItem(arguments, 1));
				if(depth > MAX_PERFT_DEPTH) {
					std::cout << "Depth is greater than MAX_PERFT_DEPTH = " << MAX_PERFT_DEPTH << "; will only go to depth " << MAX_PERFT_DEPTH << std::endl;
					depth = MAX_PERFT_DEPTH;
				}
				FunctionTiming timing = timeFunction([&]() {
					return perftTt(gameState, depth);
				});
				std::cout << std::format("Depth {}: Found {} nodes in {} ({})", depth, timing.nodesSearched, timing.duration, timing.nodesPerSecond) << std::endl;
			} else if(command == "selftest") {
				if(runSelfTest()) runThreadTest();
			} else if(command == "bench") {
				runBench();
			} else if(command == "search") {
				depth_t depth = std::stoi(getItem(arguments, 1));
				eval_t eval;
				nodesSearched = 0;
				FunctionTiming timing = timeFunction([&]() {
					eval = search(gameState, -MAX_EVAL, MAX_EVAL, depth);
					return nodesSearched;
				});
				std::cout << std::format("Depth {}: Found {} nodes; Eval = {} in {} ({})", depth, nodesSearched, eval, timing.duration, timing.nodesPerSecond) << std::endl;
			} else if(command == "bestmove") {
				depth_t depth = std::stoi(getItem(arguments, 1));
				nodesSearched = 0;
				uint32_t bestMove = 0;
				FunctionTiming timing = timeFunction([&]() {
					bestMove = findBestMove(gameState, depth);
					return nodesSearched;
				});
				gameState.makeMove(bestMove, true, true);
				std::cout << std::format("Depth {}: Best move = {}; Current eval = {}; found {} nodes in {} ({})", depth, stringifyMove(bestMove), gameState.absEval, nodesSearched, timing.duration, timing.nodesPerSecond) << std::endl;
				gameState.unmakeMove();
			} else if(command == "threads") {
				searchThreadCount = std::max(1u, static_cast<unsigned>(std::stoi(getItem(arguments, 1))));
				std::cout << "log Search threads = " << searchThreadCount << std::endl;
			} else if(command == "searchmt") {
				unsigned threadCount = std::max(1u, static_cast<unsigned>(std::stoi(getItem(arguments, 1))));
				depth_t depth = std::stoi(getItem(arguments, 2));
				using clock = std::chrono::steady_clock;
				auto start = clock::now();
				SearchResult result = findBestMoveThreads(gameState, depth, std::numeric_limits<float>::infinity(), threadCount);
				auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - start);
				std::cout << std::format("Threads {}: depth {} — best move {}; score {}; {} nodes in {}", threadCount, result.depth, stringifyMove(result.bestMove), result.score, result.nodes, elapsed) << std::endl;
			} else if(command == "ttsize") {
				outputTtSize();
			} else if(command == "pieces") {
				for(size_t i = 0; i < PieceTable.size(); i++) {
					std::cout << std::format("{}: {}; value: {}; promotion: {}", i, PieceTable[i].name, basePieceValues[i], PieceTable[PieceTable[i].promotion].name) << std::endl;
				}
			} else if(command == "values") {
				for(size_t i = 0; i < PieceTable.size(); i++) {
					std::cout << PieceTable[i].name << "," << basePieceValues[i] << std::endl;
				}
			}
		}
	}
	
	return 0;
}