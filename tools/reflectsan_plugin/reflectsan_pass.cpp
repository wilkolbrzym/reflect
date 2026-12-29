// ReflectSan Clang 23 new-pass-manager prototype pass.
//
// Deterministic proof-based check elision for scalar integer arithmetic:
// division and remainder checks, signed overflow checks, and shift exponent
// checks. See docs/design/reflectsan.md sections 6.1, 7.4, and 8 for the
// contract; docs/design/reflectsan-benchmark.md records measurements.

#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/Alignment.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/KnownBits.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/ModuleUtils.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::uint64_t fnv_offset_basis = 14695981039346656037ULL;
constexpr std::uint64_t fnv_prime = 1099511628211ULL;

std::uint64_t hash_bytes(std::uint64_t hash, llvm::StringRef data) {
  for (const char character : data) {
    hash ^= static_cast<std::uint64_t>(
        static_cast<unsigned char>(character));
    hash *= fnv_prime;
  }
  return hash;
}

std::uint64_t hash_u32(std::uint64_t hash, std::uint32_t value) {
  for (unsigned int shift = 0; shift < 32U; shift += 8U) {
    hash ^= static_cast<std::uint64_t>((value >> shift) & 0xFFU);
    hash *= fnv_prime;
  }
  return hash;
}

std::uint64_t site_key(llvm::StringRef path, std::uint32_t line,
                       std::uint32_t column, llvm::StringRef function,
                       llvm::StringRef check_class,
                       std::uint32_t ordinal) {
  std::uint64_t hash = fnv_offset_basis;
  hash = hash_bytes(hash, path);
  hash = hash_u32(hash, 0U);
  hash = hash_u32(hash, line);
  hash = hash_u32(hash, column);
  hash = hash_bytes(hash, function);
  hash = hash_u32(hash, 0U);
  hash = hash_bytes(hash, check_class);
  hash = hash_u32(hash, ordinal);
  return hash;
}

std::uint32_t fold_site_key(std::uint64_t key) {
  return static_cast<std::uint32_t>(key ^ (key >> 32U));
}

enum class proof_status : std::uint8_t {
  checked,
  elided,
  proven_violation,
};

const char* proof_status_name(proof_status status) {
  switch (status) {
    case proof_status::checked:
      return "checked";
    case proof_status::elided:
      return "elided";
    case proof_status::proven_violation:
      return "proven_violation";
  }
  return "checked";
}

enum class decision : std::uint8_t {
  unknown,
  elided,
  proven_violation,
};

struct rule_result {
  decision result = decision::unknown;
  const char* rule = "";
};

// Named rules from docs/design/reflectsan.md section 8 in fixed order. This
// prototype slice evaluates the three rules that apply to scalar integer
// arithmetic checks: const-range, known-bits, and dominating-bounds. The
// remaining rules keep their documented names and order and can only decide
// once their corresponding check classes are implemented.
constexpr const char* rule_const_range = "const-range";
constexpr const char* rule_known_bits = "known-bits";
constexpr const char* rule_dominating_bounds = "dominating-bounds";

enum class check_kind : std::uint8_t {
  division_by_zero,
  division_overflow,
  signed_overflow,
  shift_exponent,
};

const char* check_kind_suffix(check_kind kind) {
  switch (kind) {
    case check_kind::division_by_zero:
      return "division_by_zero";
    case check_kind::division_overflow:
      return "division_overflow";
    case check_kind::signed_overflow:
      return "signed_overflow";
    case check_kind::shift_exponent:
      return "shift_exponent";
  }
  return "division_by_zero";
}

std::string check_class_name(check_kind kind) {
  return std::string("ubsan_") + check_kind_suffix(kind);
}

std::string handler_name(check_kind kind) {
  return std::string("__reflectsan_") + check_kind_suffix(kind);
}

struct planned_check {
  check_kind kind = check_kind::division_by_zero;
  proof_status status = proof_status::checked;
  std::string rule{};
  std::uint32_t ordinal = 0;
  std::uint64_t key = 0;
  std::uint32_t site_id = 0;
};

struct site_record {
  std::uint32_t site_id = 0;
  std::uint64_t site_key = 0;
  std::string file{};
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string function{};
  std::string check_class{};
  std::string proof_status_text{};
  std::string proof_rule{};
  std::string witness_class{};
};

struct candidate {
  llvm::Instruction* inst = nullptr;
  llvm::Value* lhs = nullptr;
  llvm::Value* rhs = nullptr;
  std::string file{};
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string function{};
  std::vector<planned_check> checks{};
  std::size_t order = 0;
};

std::string escape_json(llvm::StringRef input) {
  std::string out;
  out.reserve(input.size() + 8U);
  for (const char character : input) {
    const unsigned char byte = static_cast<unsigned char>(character);
    switch (byte) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (byte < 0x20U) {
          static constexpr char hex[] = "0123456789abcdef";
          out += "\\u00";
          out.push_back(hex[(byte >> 4U) & 0x0FU]);
          out.push_back(hex[byte & 0x0FU]);
        } else {
          out.push_back(character);
        }
        break;
    }
  }
  return out;
}

std::string render_manifest(const std::vector<site_record>& sites) {
  std::string out = "{\"schema\":\"reflectsan.manifest.v1\",\"sites\":[";
  bool first = true;
  for (const site_record& site : sites) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    out += "{\"site_id\":";
    out += std::to_string(site.site_id);
    out += ",\"site_key\":";
    out += std::to_string(site.site_key);
    out += ",\"file\":\"";
    out += escape_json(site.file);
    out += "\",\"line\":";
    out += std::to_string(site.line);
    out += ",\"column\":";
    out += std::to_string(site.column);
    out += ",\"function\":\"";
    out += escape_json(site.function);
    out += "\",\"check_class\":\"";
    out += escape_json(site.check_class);
    out += "\",\"proof_status\":\"";
    out += escape_json(site.proof_status_text);
    out += "\",\"proof_rule\":";
    if (site.proof_rule.empty()) {
      out += "null";
    } else {
      out.push_back('"');
      out += escape_json(site.proof_rule);
      out.push_back('"');
    }
    out += ",\"witness_class\":\"";
    out += escape_json(site.witness_class);
    out += "\"}";
  }
  out += "]}\n";
  return out;
}

bool is_non_writing_assume(const llvm::Instruction& instruction) {
  const auto* call = llvm::dyn_cast<llvm::CallInst>(&instruction);
  return call != nullptr && call->getCalledFunction() != nullptr &&
         call->getCalledFunction()->getIntrinsicID() ==
             llvm::Intrinsic::assume;
}

bool instruction_writes_memory(const llvm::Instruction& instruction) {
  if (llvm::isa<llvm::LoadInst>(&instruction) ||
      is_non_writing_assume(instruction)) {
    return false;
  }
  return instruction.mayWriteToMemory();
}

// Proves that `use_value` holds the same value as `guard_operand` at
// `guard_point`. Equal SSA values match directly. For non-volatile,
// non-atomic loads from the same pointer, the result types must match exactly
// and there must be no instruction that may write memory between the guard
// load and the use along a straight-line single-successor chain. Any
// unsupported shape, mismatched type, or chain longer than 16 blocks returns
// false (unknown).
bool value_matches_at_use(llvm::Value* guard_operand,
                          llvm::Value* use_value,
                          llvm::Instruction* guard_point,
                          llvm::Instruction& use,
                          llvm::DominatorTree& dominators) {
  if (guard_operand == use_value) {
    return true;
  }
  const auto* guard_load = llvm::dyn_cast<llvm::LoadInst>(guard_operand);
  const auto* use_load = llvm::dyn_cast<llvm::LoadInst>(use_value);
  if (guard_load == nullptr || use_load == nullptr || !guard_load->isSimple() ||
      !use_load->isSimple()) {
    return false;
  }
  if (guard_load->getType() != use_load->getType()) {
    return false;
  }
  if (guard_load->getPointerOperand() != use_load->getPointerOperand()) {
    return false;
  }
  if (!dominators.dominates(guard_load, &use)) {
    return false;
  }
  llvm::BasicBlock* guard_block = guard_point->getParent();
  if (guard_load->getParent() != guard_block) {
    return false;
  }
  bool seen_guard_load = false;
  bool seen_guard_point = false;
  for (llvm::Instruction& instruction : *guard_block) {
    if (&instruction == guard_load) {
      seen_guard_load = true;
    }
    if (&instruction == guard_point) {
      seen_guard_point = seen_guard_load;
      break;
    }
  }
  if (!seen_guard_load || !seen_guard_point) {
    return false;
  }
  llvm::BasicBlock* use_block = use.getParent();
  if (use_block == nullptr) {
    return false;
  }
  if (use_block == guard_block) {
    bool after_guard_load = false;
    for (llvm::Instruction& instruction : *guard_block) {
      if (&instruction == guard_load) {
        after_guard_load = true;
        continue;
      }
      if (!after_guard_load) {
        continue;
      }
      if (&instruction == &use) {
        return true;
      }
      if (instruction.isTerminator()) {
        continue;
      }
      if (instruction_writes_memory(instruction)) {
        return false;
      }
    }
    return false;
  }
  bool after_guard_load = false;
  for (llvm::Instruction& instruction : *guard_block) {
    if (&instruction == guard_load) {
      after_guard_load = true;
      continue;
    }
    if (!after_guard_load || instruction.isTerminator()) {
      continue;
    }
    if (instruction_writes_memory(instruction)) {
      return false;
    }
  }
  llvm::BasicBlock* current = guard_block;
  unsigned int steps = 0;
  while (current != use_block) {
    if (++steps > 16U) {
      return false;
    }
    llvm::Instruction* terminator = current->getTerminator();
    if (terminator == nullptr) {
      return false;
    }
    llvm::BasicBlock* next = nullptr;
    for (unsigned int index = 0; index < terminator->getNumSuccessors();
         ++index) {
      llvm::BasicBlock* successor = terminator->getSuccessor(index);
      if (successor->getSinglePredecessor() != current) {
        continue;
      }
      if (!dominators.dominates(successor, use_block)) {
        continue;
      }
      if (next != nullptr) {
        return false;
      }
      next = successor;
    }
    if (next == nullptr) {
      return false;
    }
    current = next;
    if (current == use_block) {
      break;
    }
    for (llvm::Instruction& instruction : *current) {
      if (instruction.isTerminator()) {
        continue;
      }
      if (instruction_writes_memory(instruction)) {
        return false;
      }
    }
  }
  for (llvm::Instruction& instruction : *use_block) {
    if (&instruction == &use) {
      return true;
    }
    if (instruction.isTerminator()) {
      continue;
    }
    if (instruction_writes_memory(instruction)) {
      return false;
    }
  }
  return false;
}

// Exact pattern matching for a condition that implies `value != bad` when the
// condition evaluates to `condition_value`. Supported predicates are EQ/NE and
// the strict orderings SGT/SLT/UGT/ULT when `bad` is zero and the condition is
// true. Non-constant operand order is normalized.
bool comparison_implies_not_equal(llvm::ICmpInst* compare, llvm::Value* value,
                                  const llvm::APInt& bad,
                                  bool condition_value,
                                  llvm::Instruction* guard_point,
                                  llvm::Instruction& use,
                                  llvm::DominatorTree& dominators) {
  llvm::Value* lhs = compare->getOperand(0);
  llvm::Value* rhs = compare->getOperand(1);
  llvm::Value* other = nullptr;
  bool swapped = false;
  if (value_matches_at_use(lhs, value, guard_point, use, dominators)) {
    other = rhs;
  } else if (value_matches_at_use(rhs, value, guard_point, use,
                                  dominators)) {
    other = lhs;
    swapped = true;
  } else {
    return false;
  }
  const auto* constant = llvm::dyn_cast<llvm::ConstantInt>(other);
  if (constant == nullptr || !value->getType()->isIntegerTy()) {
    return false;
  }
  const unsigned int width = value->getType()->getIntegerBitWidth();
  const llvm::APInt& constant_value = constant->getValue();
  if (bad.getBitWidth() != width || constant_value.getBitWidth() != width) {
    return false;
  }
  llvm::CmpInst::Predicate predicate = compare->getPredicate();
  if (swapped) {
    predicate = llvm::CmpInst::getSwappedPredicate(predicate);
  }
  const bool equals_bad = constant_value == bad;
  switch (predicate) {
    case llvm::CmpInst::ICMP_NE:
      return condition_value && equals_bad;
    case llvm::CmpInst::ICMP_EQ:
      return !condition_value && equals_bad;
    case llvm::CmpInst::ICMP_SGT:
    case llvm::CmpInst::ICMP_SLT:
    case llvm::CmpInst::ICMP_UGT:
    case llvm::CmpInst::ICMP_ULT:
      return condition_value && constant_value.isZero() &&
             bad.isZero();
    default:
      return false;
  }
}

// Involves a conjunction when the condition is true, or a disjunction when the
// condition is false. The recursion depth cap is fixed and maps to unknown.
bool condition_implies_not_equal(llvm::Value* condition, llvm::Value* value,
                                 const llvm::APInt& bad,
                                 bool condition_value,
                                 llvm::Instruction* guard_point,
                                 llvm::Instruction& use,
                                 llvm::DominatorTree& dominators,
                                 unsigned depth) {
  if (depth > 8U) {
    return false;
  }
  if (auto* compare = llvm::dyn_cast<llvm::ICmpInst>(condition)) {
    return comparison_implies_not_equal(compare, value, bad,
                                        condition_value, guard_point, use,
                                        dominators);
  }
  if (auto* binary = llvm::dyn_cast<llvm::BinaryOperator>(condition)) {
    if (condition_value && binary->getOpcode() == llvm::Instruction::And) {
      return condition_implies_not_equal(binary->getOperand(0), value, bad,
                                         true, guard_point, use, dominators,
                                         depth + 1U) ||
             condition_implies_not_equal(binary->getOperand(1), value, bad,
                                         true, guard_point, use, dominators,
                                         depth + 1U);
    }
    if (!condition_value && binary->getOpcode() == llvm::Instruction::Or) {
      return condition_implies_not_equal(binary->getOperand(0), value, bad,
                                         false, guard_point, use, dominators,
                                         depth + 1U) ||
             condition_implies_not_equal(binary->getOperand(1), value, bad,
                                         false, guard_point, use, dominators,
                                         depth + 1U);
    }
  }
  return false;
}

bool assume_implies_not_equal(llvm::Function& function, llvm::Instruction& use,
                              llvm::Value* value, const llvm::APInt& bad,
                              llvm::DominatorTree& dominators) {
  for (llvm::BasicBlock& block : function) {
    for (llvm::Instruction& instruction : block) {
      auto* call = llvm::dyn_cast<llvm::CallInst>(&instruction);
      if (call == nullptr || !call->getCalledFunction() ||
          call->getCalledFunction()->getIntrinsicID() !=
              llvm::Intrinsic::assume) {
        continue;
      }
      if (call->arg_size() != 1U || !dominators.dominates(call, &use)) {
        continue;
      }
      if (condition_implies_not_equal(call->getArgOperand(0), value, bad, true,
                                      call, use, dominators, 0U)) {
        return true;
      }
    }
  }
  return false;
}

bool branch_implies_not_equal(llvm::Instruction& use, llvm::Value* value,
                              const llvm::APInt& bad,
                              llvm::DominatorTree& dominators) {
  llvm::BasicBlock* use_block = use.getParent();
  if (use_block == nullptr) {
    return false;
  }
  for (llvm::BasicBlock& block : *use_block->getParent()) {
    auto* branch = llvm::dyn_cast<llvm::CondBrInst>(block.getTerminator());
    if (branch == nullptr) {
      continue;
    }
    for (unsigned int index = 0; index < 2U; ++index) {
      llvm::BasicBlock* target = branch->getSuccessor(index);
      if (target->getSinglePredecessor() != &block) {
        continue;
      }
      if (target != use_block && !dominators.dominates(target, use_block)) {
        continue;
      }
      const bool condition_value = index == 0U;
      if (condition_implies_not_equal(branch->getCondition(), value, bad,
                                      condition_value, branch, use, dominators,
                                      0U)) {
        return true;
      }
    }
  }
  return false;
}

bool dominating_implies_not_equal(llvm::Function& function,
                                  llvm::Instruction& use, llvm::Value* value,
                                  const llvm::APInt& bad,
                                  llvm::DominatorTree& dominators) {
  return assume_implies_not_equal(function, use, value, bad, dominators) ||
         branch_implies_not_equal(use, value, bad, dominators);
}

// Signed bounds proven by a dominating condition. Missing bounds are unknown.
struct range_facts {
  bool has_lower = false;
  bool has_upper = false;
  llvm::APInt lower = llvm::APInt(1, 0U);
  llvm::APInt upper = llvm::APInt(1, 0U);
};

// Both facts hold: intersect the bounds.
range_facts intersect_range_facts(const range_facts& lhs,
                                  const range_facts& rhs) {
  range_facts result;
  if (lhs.has_lower && rhs.has_lower) {
    result.has_lower = true;
    result.lower = lhs.lower.sgt(rhs.lower) ? lhs.lower : rhs.lower;
  } else if (lhs.has_lower) {
    result.has_lower = true;
    result.lower = lhs.lower;
  } else if (rhs.has_lower) {
    result.has_lower = true;
    result.lower = rhs.lower;
  }
  if (lhs.has_upper && rhs.has_upper) {
    result.has_upper = true;
    result.upper = lhs.upper.slt(rhs.upper) ? lhs.upper : rhs.upper;
  } else if (lhs.has_upper) {
    result.has_upper = true;
    result.upper = lhs.upper;
  } else if (rhs.has_upper) {
    result.has_upper = true;
    result.upper = rhs.upper;
  }
  return result;
}

// Either fact holds: keep only bounds proven by both alternatives.
range_facts union_range_facts(const range_facts& lhs,
                              const range_facts& rhs) {
  range_facts result;
  if (lhs.has_lower && rhs.has_lower) {
    result.has_lower = true;
    result.lower = lhs.lower.slt(rhs.lower) ? lhs.lower : rhs.lower;
  }
  if (lhs.has_upper && rhs.has_upper) {
    result.has_upper = true;
    result.upper = lhs.upper.sgt(rhs.upper) ? lhs.upper : rhs.upper;
  }
  return result;
}

range_facts comparison_range_facts(llvm::ICmpInst* compare, llvm::Value* value,
                                   bool condition_value,
                                   llvm::Instruction* guard_point,
                                   llvm::Instruction& use,
                                   llvm::DominatorTree& dominators) {
  llvm::Value* lhs = compare->getOperand(0);
  llvm::Value* rhs = compare->getOperand(1);
  llvm::Value* other = nullptr;
  bool swapped = false;
  if (value_matches_at_use(lhs, value, guard_point, use, dominators)) {
    other = rhs;
  } else if (value_matches_at_use(rhs, value, guard_point, use, dominators)) {
    other = lhs;
    swapped = true;
  } else {
    return {};
  }
  const auto* constant = llvm::dyn_cast<llvm::ConstantInt>(other);
  if (constant == nullptr) {
    return {};
  }
  const unsigned int width = value->getType()->getIntegerBitWidth();
  const llvm::APInt constant_value = constant->getValue();
  if (constant_value.getBitWidth() != width) {
    return {};
  }
  llvm::CmpInst::Predicate predicate = compare->getPredicate();
  if (swapped) {
    predicate = llvm::CmpInst::getSwappedPredicate(predicate);
  }
  const llvm::APInt zero(width, 0U);
  const llvm::APInt one(width, 1U);
  const llvm::APInt signed_min = llvm::APInt::getSignedMinValue(width);
  const llvm::APInt signed_max = llvm::APInt::getSignedMaxValue(width);
  range_facts facts;
  auto set_lower_zero = [&facts, &zero]() {
    facts.has_lower = true;
    facts.lower = zero;
  };
  auto set_upper = [&facts](const llvm::APInt& bound) {
    facts.has_upper = true;
    facts.upper = bound;
  };
  auto set_lower = [&facts](const llvm::APInt& bound) {
    facts.has_lower = true;
    facts.lower = bound;
  };
  switch (predicate) {
    case llvm::CmpInst::ICMP_SLT:
      if (condition_value) {
        if (constant_value == signed_min) {
          return {};
        }
        set_upper(constant_value - one);
      } else {
        set_lower(constant_value);
      }
      break;
    case llvm::CmpInst::ICMP_SLE:
      if (condition_value) {
        set_upper(constant_value);
      } else {
        if (constant_value == signed_max) {
          return {};
        }
        set_lower(constant_value + one);
      }
      break;
    case llvm::CmpInst::ICMP_SGT:
      if (condition_value) {
        if (constant_value == signed_max) {
          return {};
        }
        set_lower(constant_value + one);
      } else {
        set_upper(constant_value);
      }
      break;
    case llvm::CmpInst::ICMP_SGE:
      if (condition_value) {
        set_lower(constant_value);
      } else {
        if (constant_value == signed_min) {
          return {};
        }
        set_upper(constant_value - one);
      }
      break;
    case llvm::CmpInst::ICMP_ULT:
      if (condition_value) {
        if (constant_value.isSignBitSet() || constant_value.isZero()) {
          return {};
        }
        set_lower_zero();
        set_upper(constant_value - one);
      }
      break;
    case llvm::CmpInst::ICMP_UGE:
      if (!condition_value) {
        if (constant_value.isSignBitSet() || constant_value.isZero()) {
          return {};
        }
        set_lower_zero();
        set_upper(constant_value - one);
      }
      break;
    case llvm::CmpInst::ICMP_ULE:
      if (condition_value) {
        if (constant_value.isSignBitSet()) {
          return {};
        }
        set_lower_zero();
        set_upper(constant_value);
      }
      break;
    case llvm::CmpInst::ICMP_UGT:
      if (!condition_value) {
        if (constant_value.isSignBitSet()) {
          return {};
        }
        set_lower_zero();
        set_upper(constant_value);
      }
      break;
    default:
      return {};
  }
  return facts;
}

// Involves a conjunction when the condition is true, or a disjunction when the
// condition is false. The recursion depth cap is fixed and maps to unknown.
range_facts condition_range_facts(llvm::Value* condition, llvm::Value* value,
                                  bool condition_value,
                                  llvm::Instruction* guard_point,
                                  llvm::Instruction& use,
                                  llvm::DominatorTree& dominators,
                                  unsigned int depth) {
  if (depth > 8U) {
    return {};
  }
  if (auto* compare = llvm::dyn_cast<llvm::ICmpInst>(condition)) {
    return comparison_range_facts(compare, value, condition_value, guard_point,
                                  use, dominators);
  }
  if (auto* binary = llvm::dyn_cast<llvm::BinaryOperator>(condition)) {
    llvm::Instruction::BinaryOps opcode = binary->getOpcode();
    if (opcode == llvm::Instruction::And ||
        opcode == llvm::Instruction::Or) {
      const range_facts lhs =
          condition_range_facts(binary->getOperand(0), value, condition_value,
                                guard_point, use, dominators, depth + 1U);
      const range_facts rhs =
          condition_range_facts(binary->getOperand(1), value, condition_value,
                                guard_point, use, dominators, depth + 1U);
      const bool conjunction =
          (opcode == llvm::Instruction::And && condition_value) ||
          (opcode == llvm::Instruction::Or && !condition_value);
      return conjunction ? intersect_range_facts(lhs, rhs)
                         : union_range_facts(lhs, rhs);
    }
  }
  return {};
}

range_facts dominating_range_for_value(llvm::Function& function,
                                       llvm::Instruction& use,
                                       llvm::Value* value,
                                       llvm::DominatorTree& dominators) {
  range_facts result;
  for (llvm::BasicBlock& block : function) {
    for (llvm::Instruction& instruction : block) {
      auto* call = llvm::dyn_cast<llvm::CallInst>(&instruction);
      if (call == nullptr || call->getCalledFunction() == nullptr ||
          call->getCalledFunction()->getIntrinsicID() !=
              llvm::Intrinsic::assume) {
        continue;
      }
      if (call->arg_size() != 1U || !dominators.dominates(call, &use)) {
        continue;
      }
      result = intersect_range_facts(
          result,
          condition_range_facts(call->getArgOperand(0), value, true, call, use,
                                dominators, 0U));
    }
  }
  llvm::BasicBlock* use_block = use.getParent();
  if (use_block == nullptr) {
    return result;
  }
  for (llvm::BasicBlock& block : *use_block->getParent()) {
    auto* branch = llvm::dyn_cast<llvm::CondBrInst>(block.getTerminator());
    if (branch == nullptr) {
      continue;
    }
    for (unsigned int index = 0; index < 2U; ++index) {
      llvm::BasicBlock* target = branch->getSuccessor(index);
      if (target->getSinglePredecessor() != &block) {
        continue;
      }
      if (target != use_block && !dominators.dominates(target, use_block)) {
        continue;
      }
      result = intersect_range_facts(
          result, condition_range_facts(branch->getCondition(), value,
                                        index == 0U, branch, use, dominators,
                                        0U));
    }
  }
  return result;
}

struct signed_interval {
  llvm::APInt min;
  llvm::APInt max;
};

signed_interval full_signed_interval(unsigned int width) {
  return {llvm::APInt::getSignedMinValue(width),
          llvm::APInt::getSignedMaxValue(width)};
}

signed_interval known_bits_interval(const llvm::KnownBits& known) {
  const unsigned int width = known.getBitWidth();
  const llvm::APInt sign_bit = llvm::APInt::getSignMask(width);
  if (known.isNonNegative() || known.isNegative()) {
    return {known.One, ~known.Zero};
  }
  return {known.One | sign_bit, (~known.Zero) & (~sign_bit)};
}

signed_interval apply_range_facts(signed_interval base,
                                  const range_facts& facts) {
  if (facts.has_lower && facts.lower.sgt(base.min)) {
    base.min = facts.lower;
  }
  if (facts.has_upper && facts.upper.slt(base.max)) {
    base.max = facts.upper;
  }
  return base;
}

bool interval_operation_fits(llvm::Instruction::BinaryOps opcode,
                             const signed_interval& lhs,
                             const signed_interval& rhs,
                             unsigned int width) {
  const unsigned int extended_width = width * 2U;
  const llvm::APInt lhs_min = lhs.min.sext(extended_width);
  const llvm::APInt lhs_max = lhs.max.sext(extended_width);
  const llvm::APInt rhs_min = rhs.min.sext(extended_width);
  const llvm::APInt rhs_max = rhs.max.sext(extended_width);
  llvm::APInt result_min;
  llvm::APInt result_max;
  switch (opcode) {
    case llvm::Instruction::Add:
      result_min = lhs_min + rhs_min;
      result_max = lhs_max + rhs_max;
      break;
    case llvm::Instruction::Sub:
      result_min = lhs_min - rhs_max;
      result_max = lhs_max - rhs_min;
      break;
    case llvm::Instruction::Mul: {
      const llvm::APInt products[4] = {
          lhs_min * rhs_min,
          lhs_min * rhs_max,
          lhs_max * rhs_min,
          lhs_max * rhs_max,
      };
      result_min = products[0];
      result_max = products[0];
      for (unsigned int index = 1U; index < 4U; ++index) {
        if (products[index].slt(result_min)) {
          result_min = products[index];
        }
        if (products[index].sgt(result_max)) {
          result_max = products[index];
        }
      }
      break;
    }
    default:
      return false;
  }
  const llvm::APInt limit_min =
      llvm::APInt::getSignedMinValue(width).sext(extended_width);
  const llvm::APInt limit_max =
      llvm::APInt::getSignedMaxValue(width).sext(extended_width);
  return result_min.sge(limit_min) && result_max.sle(limit_max);
}

rule_result evaluate_shift_exponent(llvm::Instruction& inst,
                                    llvm::Value* exponent,
                                    llvm::Function& function,
                                    llvm::DominatorTree& dominators) {
  const unsigned int width = exponent->getType()->getIntegerBitWidth();
  const llvm::APInt width_value(width, static_cast<std::uint64_t>(width));
  // const-range: the exponent is the only operand of this check contract.
  if (const auto* constant = llvm::dyn_cast<llvm::ConstantInt>(exponent)) {
    if (constant->getValue().uge(width_value)) {
      return {decision::proven_violation, rule_const_range};
    }
    return {decision::elided, rule_const_range};
  }
  // known-bits: the unsigned maximum consistent with known bits is below the
  // operand width, which proves the exponent is in [0, width).
  const llvm::KnownBits known =
      llvm::computeKnownBits(exponent, inst.getModule()->getDataLayout());
  const llvm::APInt unsigned_max = ~known.Zero;
  if (unsigned_max.ult(width_value)) {
    return {decision::elided, rule_known_bits};
  }
  // dominating-bounds: dominating guards prove 0 <= exponent < width.
  const range_facts facts =
      dominating_range_for_value(function, inst, exponent, dominators);
  const llvm::APInt zero(width, 0U);
  const llvm::APInt maximum_valid(width,
                                  static_cast<std::uint64_t>(width - 1U));
  if (facts.has_lower && facts.has_upper && facts.lower.sge(zero) &&
      facts.upper.sle(maximum_valid)) {
    return {decision::elided, rule_dominating_bounds};
  }
  return {};
}

rule_result evaluate_signed_overflow(llvm::Instruction& inst,
                                     llvm::Instruction::BinaryOps opcode,
                                     llvm::Value* lhs, llvm::Value* rhs,
                                     llvm::Function& function,
                                     llvm::DominatorTree& dominators) {
  const unsigned int width = lhs->getType()->getIntegerBitWidth();
  const auto* lhs_constant = llvm::dyn_cast<llvm::ConstantInt>(lhs);
  const auto* rhs_constant = llvm::dyn_cast<llvm::ConstantInt>(rhs);
  // const-range: both operands are constants evaluated at extended width.
  if (lhs_constant != nullptr && rhs_constant != nullptr) {
    const signed_interval left{lhs_constant->getValue(),
                               lhs_constant->getValue()};
    const signed_interval right{rhs_constant->getValue(),
                                rhs_constant->getValue()};
    if (!interval_operation_fits(opcode, left, right, width)) {
      return {decision::proven_violation, rule_const_range};
    }
    return {decision::elided, rule_const_range};
  }
  // known-bits: derive a signed interval from known bits of both operands and
  // prove the extended-width result range fits the destination width.
  const llvm::DataLayout& layout = inst.getModule()->getDataLayout();
  const signed_interval left_known =
      known_bits_interval(llvm::computeKnownBits(lhs, layout));
  const signed_interval right_known =
      known_bits_interval(llvm::computeKnownBits(rhs, layout));
  if (interval_operation_fits(opcode, left_known, right_known, width)) {
    return {decision::elided, rule_known_bits};
  }
  // dominating-bounds: constants are exact and dominating guards narrow the
  // remaining operand ranges before interval evaluation.
  signed_interval left = full_signed_interval(width);
  signed_interval right = full_signed_interval(width);
  if (lhs_constant != nullptr) {
    left = {lhs_constant->getValue(), lhs_constant->getValue()};
  } else {
    left = apply_range_facts(
        left, dominating_range_for_value(function, inst, lhs, dominators));
  }
  if (rhs_constant != nullptr) {
    right = {rhs_constant->getValue(), rhs_constant->getValue()};
  } else {
    right = apply_range_facts(
        right, dominating_range_for_value(function, inst, rhs, dominators));
  }
  if (interval_operation_fits(opcode, left, right, width)) {
    return {decision::elided, rule_dominating_bounds};
  }
  return {};
}

rule_result evaluate_division_by_zero(llvm::Instruction& inst,
                                      llvm::Value* divisor,
                                      llvm::Function& function,
                                      llvm::DominatorTree& dominators) {
  // const-range: the only operand of this check contract is the divisor.
  if (const auto* constant = llvm::dyn_cast<llvm::ConstantInt>(divisor)) {
    if (constant->isZero()) {
      return {decision::proven_violation, rule_const_range};
    }
    return {decision::elided, rule_const_range};
  }
  // known-bits: a known-one bit proves the divisor is nonzero.
  llvm::KnownBits known = llvm::computeKnownBits(
      divisor, inst.getModule()->getDataLayout());
  if (known.isNonZero()) {
    return {decision::elided, rule_known_bits};
  }
  const unsigned int width = divisor->getType()->getIntegerBitWidth();
  if (dominating_implies_not_equal(function, inst, divisor,
                                   llvm::APInt(width, 0U), dominators)) {
    return {decision::elided, rule_dominating_bounds};
  }
  return {};
}

rule_result evaluate_division_overflow(llvm::Instruction& inst,
                                       llvm::Value* dividend,
                                       llvm::Value* divisor,
                                       llvm::Function& function,
                                       llvm::DominatorTree& dominators) {
  const unsigned int width = dividend->getType()->getIntegerBitWidth();
  // const-range: both operands of this check contract are constants.
  const auto* dividend_constant = llvm::dyn_cast<llvm::ConstantInt>(dividend);
  const auto* divisor_constant = llvm::dyn_cast<llvm::ConstantInt>(divisor);
  if (dividend_constant != nullptr && divisor_constant != nullptr) {
    const llvm::APInt int_min = llvm::APInt::getSignedMinValue(width);
    const llvm::APInt minus_one = llvm::APInt::getAllOnes(width);
    if (dividend_constant->getValue() == int_min &&
        divisor_constant->getValue() == minus_one) {
      return {decision::proven_violation, rule_const_range};
    }
    return {decision::elided, rule_const_range};
  }
  // known-bits: prove the divisor is not -1 or the dividend is not INT_MIN.
  const llvm::APInt int_min = llvm::APInt::getSignedMinValue(width);
  const llvm::APInt minus_one = llvm::APInt::getAllOnes(width);
  const llvm::DataLayout& layout = inst.getModule()->getDataLayout();
  if (divisor_constant != nullptr &&
      divisor_constant->getValue() != minus_one) {
    return {decision::elided, rule_known_bits};
  }
  if (dividend_constant != nullptr &&
      dividend_constant->getValue() != int_min) {
    return {decision::elided, rule_known_bits};
  }
  if (divisor_constant == nullptr) {
    const llvm::KnownBits divisor_known =
        llvm::computeKnownBits(divisor, layout);
    // Any known-zero bit rules out all-ones (-1).
    if (!divisor_known.Zero.isZero()) {
      return {decision::elided, rule_known_bits};
    }
  }
  if (dividend_constant == nullptr) {
    const llvm::KnownBits dividend_known =
        llvm::computeKnownBits(dividend, layout);
    // INT_MIN is the sign bit set and every other bit clear. The dividend is
    // proven not INT_MIN if the sign is known clear or any other bit is known
    // set.
    if (!dividend_known.isUnknown()) {
      const llvm::APInt non_sign =
          ~llvm::APInt::getSignedMinValue(width);
      if (dividend_known.Zero.isSignBitSet() ||
          !(dividend_known.One & non_sign).isZero()) {
        return {decision::elided, rule_known_bits};
      }
    }
  }
  if (dominating_implies_not_equal(function, inst, divisor, minus_one,
                                   dominators) ||
      dominating_implies_not_equal(function, inst, dividend, int_min,
                                   dominators)) {
    return {decision::elided, rule_dominating_bounds};
  }
  return {};
}

bool is_scalar_integer_division(const llvm::Instruction& instruction,
                                bool& is_signed) {
  const auto* binary = llvm::dyn_cast<llvm::BinaryOperator>(&instruction);
  if (binary == nullptr || !binary->getType()->isIntegerTy()) {
    return false;
  }
  switch (binary->getOpcode()) {
    case llvm::Instruction::SDiv:
    case llvm::Instruction::SRem:
      is_signed = true;
      return true;
    case llvm::Instruction::UDiv:
    case llvm::Instruction::URem:
      is_signed = false;
      return true;
    default:
      return false;
  }
}

bool is_signed_overflow_candidate(const llvm::Instruction& instruction,
                                  llvm::Instruction::BinaryOps& opcode) {
  const auto* binary = llvm::dyn_cast<llvm::BinaryOperator>(&instruction);
  if (binary == nullptr || !binary->getType()->isIntegerTy() ||
      !binary->hasNoSignedWrap()) {
    return false;
  }
  switch (binary->getOpcode()) {
    case llvm::Instruction::Add:
    case llvm::Instruction::Sub:
    case llvm::Instruction::Mul:
      opcode = binary->getOpcode();
      return true;
    default:
      return false;
  }
}

bool is_scalar_shift_candidate(const llvm::Instruction& instruction) {
  const auto* binary = llvm::dyn_cast<llvm::BinaryOperator>(&instruction);
  if (binary == nullptr || !binary->getType()->isIntegerTy()) {
    return false;
  }
  switch (binary->getOpcode()) {
    case llvm::Instruction::Shl:
    case llvm::Instruction::LShr:
    case llvm::Instruction::AShr:
      return true;
    default:
      return false;
  }
}

void apply_rule_result(planned_check& check, const rule_result& result) {
  if (result.result == decision::elided) {
    check.status = proof_status::elided;
    check.rule = result.rule;
  } else if (result.result == decision::proven_violation) {
    check.status = proof_status::proven_violation;
    check.rule = result.rule;
  } else {
    check.status = proof_status::checked;
    check.rule.clear();
  }
}

void assign_site_identities(std::vector<candidate>& candidates) {
  struct keyed_site {
    std::string file{};
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::string function{};
    std::string check_class{};
    std::size_t candidate_index = 0;
    std::size_t check_index = 0;
    std::size_t order = 0;
  };
  std::vector<keyed_site> sites;
  for (std::size_t candidate_index = 0; candidate_index < candidates.size();
       ++candidate_index) {
    candidate& item = candidates[candidate_index];
    for (std::size_t check_index = 0; check_index < item.checks.size();
         ++check_index) {
      sites.push_back(keyed_site{
          item.file,
          item.line,
          item.column,
          item.function,
          check_class_name(item.checks[check_index].kind),
          candidate_index,
          check_index,
          item.order,
      });
    }
  }
  std::sort(sites.begin(), sites.end(),
            [](const keyed_site& lhs, const keyed_site& rhs) {
              if (lhs.file != rhs.file) {
                return lhs.file < rhs.file;
              }
              if (lhs.line != rhs.line) {
                return lhs.line < rhs.line;
              }
              if (lhs.column != rhs.column) {
                return lhs.column < rhs.column;
              }
              if (lhs.function != rhs.function) {
                return lhs.function < rhs.function;
              }
              if (lhs.check_class != rhs.check_class) {
                return lhs.check_class < rhs.check_class;
              }
              return lhs.order < rhs.order;
            });
  std::uint32_t ordinal = 0;
  std::string previous_file;
  std::uint32_t previous_line = 0;
  std::uint32_t previous_column = 0;
  std::string previous_function;
  std::string previous_check_class;
  bool first = true;
  for (keyed_site& site : sites) {
    if (first || site.file != previous_file || site.line != previous_line ||
        site.column != previous_column || site.function != previous_function ||
        site.check_class != previous_check_class) {
      ordinal = 0;
      previous_file = site.file;
      previous_line = site.line;
      previous_column = site.column;
      previous_function = site.function;
      previous_check_class = site.check_class;
      first = false;
    } else {
      ++ordinal;
    }
    planned_check& check = candidates[site.candidate_index]
                               .checks[site.check_index];
    check.ordinal = ordinal;
    check.key = site_key(site.file, site.line, site.column, site.function,
                         site.check_class, ordinal);
    check.site_id = fold_site_key(check.key);
  }
}

void report_collision(llvm::StringRef what, const site_record& first,
                      const site_record& second, std::uint64_t value) {
  llvm::report_fatal_error(
      llvm::Twine("reflectsan: ") + what + " collision " +
          llvm::Twine(value) + " between " + first.file + ":" +
          llvm::Twine(std::to_string(first.line)) + ":" +
          llvm::Twine(std::to_string(first.column)) + " " + first.function +
          " " + first.check_class + " and " + second.file + ":" +
          llvm::Twine(std::to_string(second.line)) + ":" +
          llvm::Twine(std::to_string(second.column)) + " " +
          second.function + " " + second.check_class,
      false);
}

llvm::Function* get_or_declare_handler(llvm::Module& module,
                                       llvm::StringRef name) {
  llvm::Function* function = module.getFunction(name);
  if (function != nullptr) {
    return function;
  }
  llvm::LLVMContext& context = module.getContext();
  llvm::FunctionType* type = llvm::FunctionType::get(
      llvm::Type::getVoidTy(context), {llvm::Type::getInt32Ty(context)}, false);
  function = llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage,
                                    name, module);
  function->addFnAttr(llvm::Attribute::NoReturn);
  function->addFnAttr(llvm::Attribute::NoUnwind);
  return function;
}

void instrument_candidate(llvm::Module& module, candidate& item) {
  llvm::Instruction* instruction = item.inst;
  llvm::Function* function = instruction->getFunction();
  llvm::BasicBlock* original = instruction->getParent();
  bool has_proven = false;
  for (const planned_check& check : item.checks) {
    if (check.status == proof_status::proven_violation) {
      has_proven = true;
      break;
    }
  }
  if (has_proven) {
    // Move the operation out of the original block so the proven-failing
    // operation is unreachable, then emit exactly one unconditional trap for
    // the first proven violation in fixed check order.
    original->splitBasicBlock(instruction, "reflectsan.cont");
    for (const planned_check& check : item.checks) {
      if (check.status != proof_status::proven_violation) {
        continue;
      }
      const std::string handler_text = handler_name(check.kind);
      llvm::BasicBlock* trap = llvm::BasicBlock::Create(
          module.getContext(),
          "reflectsan.trap." + std::to_string(check.site_id), function);
      llvm::IRBuilder<> trap_builder(trap);
      llvm::Function* handler =
          get_or_declare_handler(module, handler_text);
      trap_builder.CreateCall(
          handler, {llvm::ConstantInt::get(
                       llvm::Type::getInt32Ty(module.getContext()),
                       check.site_id)});
      trap_builder.CreateUnreachable();
      llvm::Instruction* terminator = original->getTerminator();
      llvm::IRBuilder<> builder(terminator);
      builder.CreateBr(trap);
      terminator->eraseFromParent();
      return;
    }
  }
  std::vector<const planned_check*> checked;
  for (const planned_check& check : item.checks) {
    if (check.status == proof_status::checked) {
      checked.push_back(&check);
    }
  }
  if (checked.empty()) {
    return;
  }
  // Split at the operation so all guards precede it and the continuation
  // starts with the original instruction.
  llvm::BasicBlock* continuation =
      original->splitBasicBlock(instruction, "reflectsan.cont");
  llvm::Instruction* original_terminator = original->getTerminator();
  std::vector<llvm::BasicBlock*> check_blocks;
  check_blocks.push_back(original);
  for (std::size_t index = 1; index < checked.size(); ++index) {
    llvm::BasicBlock* block = llvm::BasicBlock::Create(
        module.getContext(),
        "reflectsan.check." + std::to_string(checked[index]->site_id),
        function, continuation);
    llvm::IRBuilder<> builder(block);
    builder.CreateBr(continuation);
    check_blocks.push_back(block);
  }
  for (std::size_t index = 0; index < checked.size(); ++index) {
    const planned_check& check = *checked[index];
    llvm::BasicBlock* block = check_blocks[index];
    llvm::Instruction* terminator = block->getTerminator();
    llvm::IRBuilder<> builder(terminator);
    const unsigned int width = item.lhs->getType()->getIntegerBitWidth();
    llvm::Value* condition = nullptr;
    switch (check.kind) {
      case check_kind::division_by_zero:
        condition = builder.CreateICmpEQ(
            item.rhs, llvm::ConstantInt::get(item.rhs->getType(), 0U),
            "reflectsan.divzero");
        break;
      case check_kind::division_overflow: {
        llvm::Value* divisor_is_minus_one = builder.CreateICmpEQ(
            item.rhs,
            llvm::ConstantInt::get(item.rhs->getType(),
                                   llvm::APInt::getAllOnes(width)),
            "reflectsan.divisor.minus1");
        llvm::Value* dividend_is_int_min = builder.CreateICmpEQ(
            item.lhs,
            llvm::ConstantInt::get(item.lhs->getType(),
                                   llvm::APInt::getSignedMinValue(width)),
            "reflectsan.dividend.intmin");
        condition = builder.CreateAnd(divisor_is_minus_one,
                                      dividend_is_int_min,
                                      "reflectsan.divoverflow");
        break;
      }
      case check_kind::signed_overflow: {
        const auto* binary =
            llvm::cast<llvm::BinaryOperator>(item.inst);
        llvm::Intrinsic::ID intrinsic_id = llvm::Intrinsic::not_intrinsic;
        switch (binary->getOpcode()) {
          case llvm::Instruction::Add:
            intrinsic_id = llvm::Intrinsic::sadd_with_overflow;
            break;
          case llvm::Instruction::Sub:
            intrinsic_id = llvm::Intrinsic::ssub_with_overflow;
            break;
          case llvm::Instruction::Mul:
            intrinsic_id = llvm::Intrinsic::smul_with_overflow;
            break;
          default:
            break;
        }
        llvm::Function* intrinsic = llvm::Intrinsic::getOrInsertDeclaration(
            item.inst->getModule(), intrinsic_id, {item.lhs->getType()});
        llvm::CallInst* overflow_value =
            builder.CreateCall(intrinsic, {item.lhs, item.rhs},
                               "reflectsan.overflow");
        condition = builder.CreateExtractValue(
            overflow_value, {1U}, "reflectsan.overflow.flag");
        break;
      }
      case check_kind::shift_exponent:
        condition = builder.CreateICmpUGE(
            item.rhs,
            llvm::ConstantInt::get(
                item.rhs->getType(),
                llvm::APInt(width, static_cast<std::uint64_t>(width))),
            "reflectsan.shift.exponent");
        break;
    }
    const std::string handler_text = handler_name(check.kind);
    llvm::BasicBlock* trap = llvm::BasicBlock::Create(
        module.getContext(),
        "reflectsan.trap." + std::to_string(check.site_id), function,
        continuation);
    llvm::IRBuilder<> trap_builder(trap);
    llvm::Function* handler = get_or_declare_handler(module, handler_text);
    trap_builder.CreateCall(
        handler, {llvm::ConstantInt::get(
                     llvm::Type::getInt32Ty(module.getContext()),
                     check.site_id)});
    trap_builder.CreateUnreachable();
    llvm::BasicBlock* next =
        index + 1U < checked.size() ? check_blocks[index + 1U] : continuation;
    builder.CreateCondBr(condition, trap, next);
    if (terminator == original_terminator) {
      original_terminator->eraseFromParent();
      original_terminator = nullptr;
    } else {
      terminator->eraseFromParent();
    }
  }
}

llvm::cl::opt<std::string> manifest_path(
    "reflectsan-manifest",
    llvm::cl::desc("Write the deterministic ReflectSan site manifest JSON"),
    llvm::cl::value_desc("path"), llvm::cl::init(""));

bool write_manifest(llvm::StringRef path, llvm::StringRef contents) {
  std::error_code error;
  llvm::raw_fd_ostream stream(path, error, llvm::sys::fs::OF_Text);
  if (error) {
    llvm::report_fatal_error(llvm::Twine("reflectsan: cannot open manifest ") +
                                 path + ": " + error.message(),
                             false);
  }
  stream << contents;
  stream.flush();
  return true;
}

class ReflectSanPass : public llvm::PassInfoMixin<ReflectSanPass> {
 public:
  llvm::PreservedAnalyses run(llvm::Module& module,
                              llvm::ModuleAnalysisManager&) {
    std::vector<llvm::Function*> functions;
    for (llvm::Function& function : module) {
      if (function.isDeclaration() || function.getName().starts_with(
                                           "__reflectsan_")) {
        continue;
      }
      functions.push_back(&function);
    }
    std::sort(functions.begin(), functions.end(),
              [](const llvm::Function* lhs, const llvm::Function* rhs) {
                return lhs->getName() < rhs->getName();
              });
    std::vector<candidate> candidates;
    std::size_t order = 0;
    for (llvm::Function* function : functions) {
      llvm::DominatorTree dominators(*function);
      for (llvm::BasicBlock& block : *function) {
        for (llvm::Instruction& instruction : block) {
          bool is_signed = false;
          const bool is_division =
              is_scalar_integer_division(instruction, is_signed);
          llvm::Instruction::BinaryOps overflow_opcode =
              llvm::Instruction::Add;
          const bool is_signed_overflow =
              !is_division &&
              is_signed_overflow_candidate(instruction, overflow_opcode);
          const bool is_shift =
              !is_division && !is_signed_overflow &&
              is_scalar_shift_candidate(instruction);
          if (!is_division && !is_signed_overflow && !is_shift) {
            continue;
          }
          auto* binary = llvm::cast<llvm::BinaryOperator>(&instruction);
          candidate item;
          item.inst = &instruction;
          item.lhs = binary->getOperand(0);
          item.rhs = binary->getOperand(1);
          item.function = function->getName().str();
          const llvm::DebugLoc& debug_location = instruction.getDebugLoc();
          if (debug_location) {
            item.file = debug_location->getFilename().str();
            item.line = debug_location->getLine();
            item.column = debug_location->getColumn();
            if (item.file.empty()) {
              item.file = debug_location->getDirectory().str();
            }
          } else {
            item.file = module.getSourceFileName();
            item.line = 0;
            item.column = 0;
          }
          item.order = order++;
          if (is_division) {
            // Fixed check order: division/remainder by zero, then signed
            // INT_MIN / -1 overflow for signed operations.
            planned_check zero_check;
            zero_check.kind = check_kind::division_by_zero;
            apply_rule_result(
                zero_check,
                evaluate_division_by_zero(instruction, item.rhs, *function,
                                          dominators));
            item.checks.push_back(std::move(zero_check));
            if (is_signed) {
              planned_check overflow_check;
              overflow_check.kind = check_kind::division_overflow;
              apply_rule_result(
                  overflow_check,
                  evaluate_division_overflow(instruction, item.lhs, item.rhs,
                                             *function, dominators));
              item.checks.push_back(std::move(overflow_check));
            }
          } else if (is_signed_overflow) {
            planned_check overflow_check;
            overflow_check.kind = check_kind::signed_overflow;
            apply_rule_result(
                overflow_check,
                evaluate_signed_overflow(instruction, overflow_opcode, item.lhs,
                                         item.rhs, *function, dominators));
            item.checks.push_back(std::move(overflow_check));
          } else {
            planned_check shift_check;
            shift_check.kind = check_kind::shift_exponent;
            apply_rule_result(
                shift_check,
                evaluate_shift_exponent(instruction, item.rhs, *function,
                                        dominators));
            item.checks.push_back(std::move(shift_check));
          }
          candidates.push_back(std::move(item));
        }
      }
    }
    assign_site_identities(candidates);
    std::vector<site_record> sites;
    for (const candidate& item : candidates) {
      for (const planned_check& check : item.checks) {
        site_record record;
        record.site_id = check.site_id;
        record.site_key = check.key;
        record.file = item.file;
        record.line = item.line;
        record.column = item.column;
        record.function = item.function;
        record.check_class = check_class_name(check.kind);
        record.proof_status_text = proof_status_name(check.status);
        record.proof_rule = check.rule;
        record.witness_class = "";
        sites.push_back(std::move(record));
      }
    }
    std::sort(sites.begin(), sites.end(),
              [](const site_record& lhs, const site_record& rhs) {
                if (lhs.site_id != rhs.site_id) {
                  return lhs.site_id < rhs.site_id;
                }
                return lhs.site_key < rhs.site_key;
              });
    for (std::size_t index = 0; index < sites.size(); ++index) {
      for (std::size_t other = index + 1U; other < sites.size(); ++other) {
        if (sites[index].site_key == sites[other].site_key) {
          report_collision("site key", sites[index], sites[other],
                           sites[index].site_key);
        }
        if (sites[index].site_id == sites[other].site_id) {
          report_collision("site id", sites[index], sites[other],
                           sites[index].site_id);
        }
      }
    }
    const std::string manifest = render_manifest(sites);
    // Embed the canonical manifest in the module for deterministic audit.
    // Reference the internal constant from llvm.used so optimization and code
    // generation retain it at every optimization level.
    llvm::LLVMContext& context = module.getContext();
    if (llvm::GlobalVariable* existing =
            module.getNamedGlobal("__reflectsan_plugin_manifest")) {
      llvm::removeFromUsedLists(module, [existing](llvm::Constant* constant) {
        return constant->stripPointerCasts() == existing;
      });
      existing->eraseFromParent();
    }
    llvm::Constant* initializer = llvm::ConstantDataArray::getString(
        context, llvm::StringRef(manifest.data(), manifest.size()), true);
    auto* global = new llvm::GlobalVariable(
        module, initializer->getType(), true,
        llvm::GlobalValue::InternalLinkage, initializer,
        "__reflectsan_plugin_manifest");
    global->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
    global->setAlignment(llvm::Align(1));
    llvm::GlobalValue* used_globals[] = {global};
    llvm::appendToUsed(module, used_globals);
    for (candidate& item : candidates) {
      instrument_candidate(module, item);
    }
    // Manifest path may be supplied through -mllvm or the environment for
    // build tooling. Writing the file never changes the module contents.
    std::string path = manifest_path.empty() ? std::string{} : manifest_path;
    if (path.empty()) {
      const char* from_environment = std::getenv("REFLECTSAN_PLUGIN_MANIFEST");
      if (from_environment != nullptr) {
        path = from_environment;
      }
    }
    if (!path.empty()) {
      write_manifest(path, manifest);
    }
    // Instrumentation adds globals, declarations, blocks, and calls, so no
    // module analysis remains valid.
    return llvm::PreservedAnalyses::none();
  }
};

void register_reflectsan_pass(llvm::PassBuilder& builder) {
  builder.registerPipelineParsingCallback(
      [](llvm::StringRef name, llvm::ModulePassManager& passes,
         llvm::ArrayRef<llvm::PassBuilder::PipelineElement>) {
        if (name == "reflectsan") {
          passes.addPass(ReflectSanPass());
          return true;
        }
        return false;
      });
  builder.registerPipelineStartEPCallback(
      [](llvm::ModulePassManager& passes, llvm::OptimizationLevel) {
        passes.addPass(ReflectSanPass());
      });
}

}  // namespace

extern "C" LLVM_ATTRIBUTE_WEAK llvm::PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "reflectsan", "0.1",
          register_reflectsan_pass};
}
