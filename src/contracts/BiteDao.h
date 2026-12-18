using namespace QPI;

// ============================================================================
// BITEDAO - general purpose DAO of BITE token holders
//
// Membership (stake):
//   A BITE holder stakes by transferring the management rights of BITE shares
//   from QX to BITEDAO (QX procedure TransferShareManagementRights). The shares
//   stay in the holder wallet but cannot be moved until they are unstaked.
//   PRE_ACQUIRE_SHARES checks the minimum stake, POST_ACQUIRE_SHARES records it.
//   Leaving is the common TransferShareManagementRights procedure (same name and layout as in QX):
//   the management rights go to QX or any other contract chosen by the member, who pays its fee.
//   The remaining stake must be 0 or at least minStake, and a member whose own proposal is open
//   or who voted on an open proposal stays until it is closed. If any rule is not met, nothing
//   changes and everything is refunded.
//   BITE staked during an epoch earns revenue only from the next epoch on.
//
// Proposals and voting:
//   Any member can propose "contract index, setting number, value" with a URL
//   to the reasoning (same format as Qubic shareholder proposals) for a fee
//   that is burned. Only members propose; contracts only register settings and
//   read decisions. A member can hold BITEDAO_MAX_OPEN_PER_MEMBER open proposals,
//   so filling all slots needs that many wallets with eligible stake.
//   A general proposal (target contract 0, setting 0, value 0) asks the members a yes/no question
//   described in its URL. It follows the same rules, changes no setting and its result is kept in
//   the history. Several general proposals can be open at the same time.
//   Voting runs in the proposal epoch and the next epoch and is
//   counted at the end of the next epoch. Only eligible stake (staked before
//   the current epoch) can vote and counts in the quorums, so joining just
//   before the count does not help. A proposal passes if
//     - eligible stake of voters >= stakeQuorumPercent of all eligible stake
//     - number of voters >= walletQuorumPercent of members with eligible stake
//     - yes votes > no votes (one vote per wallet)
//   Voting costs a small fee that is burned (protects the execution fee reserve against vote spam).
//   A member who voted on an open proposal, or whose own proposal is open,
//   cannot unstake until it is closed. A member needs eligible stake to propose.
//   The results of the last BITEDAO_HISTORY_SIZE closed proposals are kept (GetHistory).
//   Passed proposals are stored in the settings table. Other contracts read it
//   with GetSetting(own contract index, setting number) and apply the value if
//   it is inside their own bounds. Index SELF_INDEX configures BITEDAO itself.
//
// Setting registry:
//   A contract that lets BITEDAO change a setting registers it, with its bounds,
//   by calling RegisterSetting (for example in every BEGIN_EPOCH). Only the
//   contract itself can register its own settings. Proposals are accepted only
//   for registered settings with a value inside the registered bounds, and a
//   passed proposal is stored only if this is still true when it is counted.
//   GetRegisteredSettings lists every registered setting for wallets and sites.
//   Removing a registration also removes its stored decision.
//
// Revenue (END_EPOCH, whole QU balance of the contract):
//   15 percent burned, 15 percent BITEDAO shareholders, 70 percent members by
//   eligible stake. Remainders and undistributable amounts are burned.
//
// Shareholder governance (standard shareholder proposals, variable type):
//   bounds of minimum stake, proposal fee and vote fee, both quorum percentages.
//   The bounds always stay inside fixed absolute limits. Moving one bound past the
//   other moves the other one too, so the order of decisions in an epoch does not matter.
//   DAO proposals are counted before shareholder decisions of the same epoch are applied.
// ============================================================================

constexpr uint64 BITEDAO_ASSET_NAME = 22308284636875074ULL; // "BITEDAO", contract shares
constexpr uint64 BITEDAO_BITE_ASSET_NAME = 1163151682ULL;  // "BITE"
constexpr uint16 BITEDAO_QX_CONTRACT_INDEX = 1;

constexpr uint64 BITEDAO_MAX_MEMBERS = 1024;   // 10B BITE supply with 10M absolute minimum stake gives 1000 members at most
constexpr uint64 BITEDAO_MAX_PROPOSALS = 32;
constexpr uint64 BITEDAO_MAX_OPEN_PER_MEMBER = 1;    // filling all slots needs 32 wallets with eligible stake
constexpr uint64 BITEDAO_MAX_SETTINGS = 1024;
constexpr uint64 BITEDAO_SETTING_KEY_FACTOR = 65536ULL; // key = contractIndex * factor + settingNumber
constexpr uint64 BITEDAO_MAX_SETTINGS_PER_CONTRACT = 32; // setting numbers 0 to 31
constexpr uint16 BITEDAO_GENERAL_PROPOSAL = 0;  // target contract of a general proposal (no contract has index 0 settings)
constexpr uint64 BITEDAO_REGISTRY_PAGE = 64;
constexpr uint64 BITEDAO_HISTORY_SIZE = 64;     // 32 proposals can close per epoch, so at least the last 2 epochs

// Revenue split in percent (fixed, nobody can change it)
constexpr uint64 BITEDAO_BURN_PERCENT = 15;
constexpr uint64 BITEDAO_SHAREHOLDER_PERCENT = 15;
constexpr uint64 BITEDAO_MEMBER_PERCENT = 70;
static_assert(BITEDAO_BURN_PERCENT + BITEDAO_SHAREHOLDER_PERCENT + BITEDAO_MEMBER_PERCENT == 100);

// Defaults
constexpr sint64 BITEDAO_DEFAULT_MIN_STAKE = 15000000LL;
constexpr sint64 BITEDAO_DEFAULT_MIN_STAKE_LOWER = 10000000LL;
constexpr sint64 BITEDAO_DEFAULT_MIN_STAKE_UPPER = 50000000LL;
constexpr sint64 BITEDAO_DEFAULT_PROPOSAL_FEE = 1000000LL;
constexpr sint64 BITEDAO_DEFAULT_PROPOSAL_FEE_LOWER = 100000LL;
constexpr sint64 BITEDAO_DEFAULT_PROPOSAL_FEE_UPPER = 100000000LL;
constexpr sint64 BITEDAO_DEFAULT_VOTE_FEE = 10000LL;
constexpr sint64 BITEDAO_DEFAULT_VOTE_FEE_LOWER = 1000LL;
constexpr sint64 BITEDAO_DEFAULT_VOTE_FEE_UPPER = 100000LL;
constexpr sint64 BITEDAO_DEFAULT_STAKE_QUORUM_PERCENT = 33;
constexpr sint64 BITEDAO_DEFAULT_WALLET_QUORUM_PERCENT = 25;

// Hard limits
constexpr sint64 BITEDAO_ABSOLUTE_MIN_STAKE = 10000000LL; // keeps the member count below BITEDAO_MAX_MEMBERS
constexpr sint64 BITEDAO_ABSOLUTE_MAX_MIN_STAKE = 50000000LL; // shareholders cannot make joining harder than this
constexpr sint64 BITEDAO_ABSOLUTE_MIN_PROPOSAL_FEE = 1LL;
constexpr sint64 BITEDAO_ABSOLUTE_MAX_PROPOSAL_FEE = 100000000LL; // shareholders cannot make proposing harder than this
constexpr sint64 BITEDAO_ABSOLUTE_MIN_VOTE_FEE = 1LL;
constexpr sint64 BITEDAO_ABSOLUTE_MAX_VOTE_FEE = 100000LL;
constexpr sint64 BITEDAO_MIN_QUORUM_PERCENT = 10;
constexpr sint64 BITEDAO_MAX_QUORUM_PERCENT = 67;
constexpr sint64 BITEDAO_SHAREHOLDER_PROPOSAL_FEE = 100LL;

// Settings of BITEDAO itself (DAO proposals with targetContract == SELF_INDEX)
constexpr uint16 BITEDAO_SETTING_MIN_STAKE = 0;
constexpr uint16 BITEDAO_SETTING_PROPOSAL_FEE = 1;
constexpr uint16 BITEDAO_SETTING_VOTE_FEE = 2;

// Shareholder proposal variables
constexpr uint64 BITEDAO_SH_VAR_MIN_STAKE_LOWER = 0;
constexpr uint64 BITEDAO_SH_VAR_MIN_STAKE_UPPER = 1;
constexpr uint64 BITEDAO_SH_VAR_PROPOSAL_FEE_LOWER = 2;
constexpr uint64 BITEDAO_SH_VAR_PROPOSAL_FEE_UPPER = 3;
constexpr uint64 BITEDAO_SH_VAR_STAKE_QUORUM = 4;
constexpr uint64 BITEDAO_SH_VAR_WALLET_QUORUM = 5;
constexpr uint64 BITEDAO_SH_VAR_VOTE_FEE_LOWER = 6;
constexpr uint64 BITEDAO_SH_VAR_VOTE_FEE_UPPER = 7;
constexpr uint64 BITEDAO_SH_VAR_COUNT = 8;

// Vote choices
constexpr uint8 BITEDAO_VOTE_NONE = 0;
constexpr uint8 BITEDAO_VOTE_YES = 1;
constexpr uint8 BITEDAO_VOTE_NO = 2;

// Results of closed proposals
constexpr uint8 BITEDAO_RESULT_PASSED = 1;
constexpr uint8 BITEDAO_RESULT_REJECTED = 2;

// Return codes
constexpr uint8 BITEDAO_OK = 0;
constexpr uint8 BITEDAO_ERROR_NOT_MEMBER = 1;
constexpr uint8 BITEDAO_ERROR_INSUFFICIENT_FEE = 2;
constexpr uint8 BITEDAO_ERROR_INVALID_PROPOSAL = 3;
constexpr uint8 BITEDAO_ERROR_DUPLICATE_PROPOSAL = 4;
constexpr uint8 BITEDAO_ERROR_NO_PROPOSAL_SLOT = 5;
constexpr uint8 BITEDAO_ERROR_PROPOSAL_NOT_ACTIVE = 6;
constexpr uint8 BITEDAO_ERROR_INVALID_VOTE = 7;
constexpr uint8 BITEDAO_ERROR_NOT_CONTRACT = 8;
constexpr uint8 BITEDAO_ERROR_INVALID_REGISTRATION = 9;
constexpr uint8 BITEDAO_ERROR_REGISTRY_FULL = 10;
constexpr uint8 BITEDAO_ERROR_NOT_ELIGIBLE = 11;
constexpr uint8 BITEDAO_ERROR_TOO_MANY_PROPOSALS = 12;
constexpr uint8 BITEDAO_ERROR_NOT_REGISTERED = 13;

// Log message types
constexpr uint32 BITEDAO_LOG_STAKE = 1;
constexpr uint32 BITEDAO_LOG_UNSTAKE = 2;
constexpr uint32 BITEDAO_LOG_PROPOSAL = 3;
constexpr uint32 BITEDAO_LOG_VOTE = 4;
constexpr uint32 BITEDAO_LOG_PROPOSAL_PASSED = 5;
constexpr uint32 BITEDAO_LOG_PROPOSAL_REJECTED = 6;
constexpr uint32 BITEDAO_LOG_DISTRIBUTION = 7;
constexpr uint32 BITEDAO_LOG_REGISTER = 8;
constexpr uint32 BITEDAO_LOG_UNREGISTER = 9;

struct BITEDAO2
{
};

struct BITEDAO : public ContractBase
{
public:
    DEFINE_SHAREHOLDER_PROPOSAL_TYPES(8, BITEDAO_ASSET_NAME);

    struct Member
    {
        uint64 amount;   // total staked BITE
        uint64 pending;  // part of amount staked in the current epoch (earns revenue from next epoch)
        Array<uint64, BITEDAO_MAX_PROPOSALS> votedProposalId; // per proposal slot: id of the proposal voted on
        Array<uint8, BITEDAO_MAX_PROPOSALS> voteChoice;       // per proposal slot: BITEDAO_VOTE_YES or BITEDAO_VOTE_NO
    };

    struct DaoProposal
    {
        id proposer;
        uint64 proposalId;   // 0 = empty slot
        sint64 value;
        uint16 targetContract;
        uint16 settingNumber;
        uint16 startEpoch;   // voting ends at the end of startEpoch + 1
        Array<uint8, 256> url; // reasoning of the proposal, like the url of Qubic shareholder proposals
    };

    struct ClosedProposal
    {
        DaoProposal proposal;
        uint64 voters;
        uint64 voterStake;
        uint64 yesVotes;
        uint64 noVotes;
        uint64 eligibleMembers;
        uint64 eligibleStake;
        uint16 closedEpoch;
        uint8 result;          // BITEDAO_RESULT_PASSED or BITEDAO_RESULT_REJECTED
    };

    struct SlotCount
    {
        uint64 voters;
        uint64 voterStake;
        uint64 yesVotes;
        uint64 noVotes;
    };

    struct SettingBounds
    {
        sint64 lower;
        sint64 upper;
    };

    struct RegisteredSetting
    {
        sint64 lower;
        sint64 upper;
        sint64 value;        // current decision, valid if hasValue
        uint16 contractIndex;
        uint16 settingNumber;
        bit hasValue;
    };

    struct Logger
    {
        uint32 contractIndex;
        uint32 type;
        id who;
        uint64 proposalId;
        sint64 amount;
        uint64 extra;
        sint8 _terminator;
    };

    struct DistributionLogger
    {
        uint32 contractIndex;
        uint32 type;
        uint64 revenue;        // QU balance distributed in this epoch
        uint64 toShareholders; // paid to the 676 BITEDAO shares
        uint64 toMembers;      // paid to members
        uint64 burned;         // burn share and remainders
        sint8 _terminator;
    };

    struct SettingLogger
    {
        uint32 contractIndex;
        uint32 type;
        id contractId;         // contract that registered the setting
        uint64 settingKey;     // contractIndex * 65536 + settingNumber
        sint64 lower;
        sint64 upper;
        sint8 _terminator;
    };

    struct ProposalLogger
    {
        uint32 contractIndex;
        uint32 type;
        id proposer;
        uint64 proposalId;
        sint64 value;
        uint64 settingKey;
        Array<uint8, 256> url;
        sint8 _terminator;
    };

    struct StateData
    {
        Asset bite;

        HashMap<id, Member, BITEDAO_MAX_MEMBERS> members;
        uint64 totalStake;

        Array<DaoProposal, BITEDAO_MAX_PROPOSALS> daoProposals;
        uint64 lastProposalId;

        // results of the last closed proposals, entry = closedCount modulo BITEDAO_HISTORY_SIZE
        Array<ClosedProposal, BITEDAO_HISTORY_SIZE> history;
        uint64 closedCount;

        // passed decisions: contractIndex * BITEDAO_SETTING_KEY_FACTOR + settingNumber -> value
        HashMap<uint64, sint64, BITEDAO_MAX_SETTINGS> settings;

        // settings that contracts opened to the DAO: same key -> bounds
        HashMap<uint64, SettingBounds, BITEDAO_MAX_SETTINGS> registry;

        // own settings, changed by DAO proposals
        sint64 minStake;
        sint64 proposalFee;
        sint64 voteFee;

        // changed by shareholder proposals
        sint64 minStakeLower;
        sint64 minStakeUpper;
        sint64 proposalFeeLower;
        sint64 proposalFeeUpper;
        sint64 stakeQuorumPercent;
        sint64 walletQuorumPercent;
        sint64 voteFeeLower;
        sint64 voteFeeUpper;

        // statistics
        uint64 totalDistributedToMembers;
        uint64 totalDistributedToShareholders;
        uint64 totalBurned;

        // shareholder proposal storage (name required by the QPI macros)
        ProposalVotingT proposals;
    };

    // ======================== INPUT / OUTPUT ========================

    struct GetSetting_input
    {
        uint16 contractIndex;
        uint16 settingNumber;
    };
    struct GetSetting_output
    {
        sint64 value;
        bit exists;
    };

    struct GetInfo_input
    {
    };
    struct GetInfo_output
    {
        uint64 memberCount;
        uint64 totalStake;
        sint64 minStake;
        sint64 proposalFee;
        sint64 minStakeLower;
        sint64 minStakeUpper;
        sint64 proposalFeeLower;
        sint64 proposalFeeUpper;
        sint64 stakeQuorumPercent;
        sint64 walletQuorumPercent;
        uint64 lastProposalId;
        uint64 totalDistributedToMembers;
        uint64 totalDistributedToShareholders;
        uint64 totalBurned;
        sint64 voteFee;
        sint64 voteFeeLower;
        sint64 voteFeeUpper;
    };

    struct GetMember_input
    {
        id member;
    };
    struct GetMember_output
    {
        uint64 amount;
        uint64 pending;
        Array<uint64, BITEDAO_MAX_PROPOSALS> votedProposalId;
        Array<uint8, BITEDAO_MAX_PROPOSALS> voteChoice;
        bit isMember;
        bit locked;   // voted on an open proposal or own proposal open: cannot unstake
    };
    struct GetMember_locals
    {
        Member member;
        DaoProposal proposal;
        sint64 slot;
    };

    struct GetProposal_input
    {
        uint64 slot;
    };
    struct GetProposal_output
    {
        DaoProposal proposal;
        uint64 voters;
        uint64 voterStake;
        uint64 yesVotes;
        uint64 noVotes;
        uint64 eligibleMembers;
        uint64 eligibleStake;
        bit active;
    };

    struct ProposalView
    {
        DaoProposal proposal;
        uint64 voters;
        uint64 voterStake;
        uint64 yesVotes;
        uint64 noVotes;
        bit active;
    };

    struct GetProposals_input
    {
    };
    struct GetProposals_output
    {
        Array<ProposalView, BITEDAO_MAX_PROPOSALS> proposals; // index = slot
        uint64 eligibleMembers;
        uint64 eligibleStake;
    };

    struct GetRegisteredSettings_input
    {
        sint64 afterIndex; // NULL_INDEX for the first page, else nextIndex of the previous page
    };
    struct GetRegisteredSettings_output
    {
        Array<RegisteredSetting, BITEDAO_REGISTRY_PAGE> entries;
        uint64 count;
        sint64 nextIndex; // NULL_INDEX if this is the last page
    };
    struct GetRegisteredSettings_locals
    {
        sint64 idx;
        uint64 key;
        SettingBounds bounds;
        RegisteredSetting entry;
    };

    typedef NoData Tally_input;
    struct Tally_output
    {
        Array<SlotCount, BITEDAO_MAX_PROPOSALS> counts; // index = slot
        uint64 eligibleMembers;
        uint64 eligibleStake;
    };
    struct Tally_locals
    {
        sint64 idx;
        Member member;
        uint64 eligible;
        Array<uint64, BITEDAO_MAX_PROPOSALS> ids;
        SlotCount count;
        uint64 slot;
        uint64 proposalId;
        uint8 choice;
    };

    struct GetProposal_locals
    {
        Tally_input tallyInput;
        Tally_output tallyOutput;
        SlotCount count;
    };

    struct GetProposals_locals
    {
        Tally_input tallyInput;
        Tally_output tallyOutput;
        SlotCount count;
        ProposalView view;
        uint64 slot;
    };

    struct GetHistory_input
    {
    };
    struct GetHistory_output
    {
        Array<ClosedProposal, BITEDAO_HISTORY_SIZE> entries; // newest has the highest proposalId; empty entries have proposalId 0
        uint64 closedCount;  // proposals closed since the start
    };

    struct AddHistory_input
    {
        ClosedProposal entry;
    };
    typedef NoData AddHistory_output;

    // Common procedure of Qubic contracts (same name and layout as in QX): leaving BITEDAO.
    struct TransferShareManagementRights_input
    {
        Asset asset;            // BITE
        sint64 numberOfShares;
        uint32 newManagingContractIndex;
    };
    struct TransferShareManagementRights_output
    {
        sint64 transferredNumberOfShares; // 0 if refused (nothing changed, everything refunded)
    };
    struct TransferShareManagementRights_locals
    {
        Member member;
        DaoProposal proposal;
        sint64 releaseResult;
        uint64 remaining;
        sint64 slot;
        bit allowed;
        Logger logger;
    };

    struct SubmitProposal_input
    {
        sint64 value;
        uint16 targetContract;
        uint16 settingNumber;
        Array<uint8, 256> url;
    };
    struct SubmitProposal_output
    {
        uint64 proposalId;
        uint64 slot;
        uint8 returnCode;
    };
    struct SubmitProposal_locals
    {
        bit valid;
        Member member;
        DaoProposal proposal;
        SettingBounds bounds;
        sint64 slot;
        sint64 freeSlot;
        uint64 openCount;
        sint64 fee;
        ProposalLogger logger;
    };

    typedef NoData SyncOwnRegistry_input;
    typedef NoData SyncOwnRegistry_output;
    struct SyncOwnRegistry_locals
    {
        SettingBounds bounds;
        SettingBounds current;
        uint64 key;
        uint64 setting;
    };

    struct RegisterSetting_input
    {
        sint64 lower;          // lower > upper removes the registration
        sint64 upper;
        uint16 settingNumber;
    };
    struct RegisterSetting_output
    {
        uint8 returnCode;
    };
    struct RegisterSetting_locals
    {
        uint64 contractIndex;
        uint64 key;
        sint64 decision;
        SettingBounds bounds;
        SettingLogger logger;
    };

    struct Vote_input
    {
        uint64 slot;
        uint64 proposalId;
        uint8 choice;
    };
    struct Vote_output
    {
        uint8 returnCode;
    };
    struct Vote_locals
    {
        Member member;
        DaoProposal proposal;
        Logger logger;
    };

    // ======================== PRIVATE HELPERS ========================

    // Counts eligible members and stake and the current votes of all open proposals in one pass over the members.
    // Only eligible stake (amount - pending) counts, both for voters and for the quorum base.
    PRIVATE_FUNCTION_WITH_LOCALS(Tally)
    {
        setMemory(output, 0);
        for (locals.slot = 0; locals.slot < BITEDAO_MAX_PROPOSALS; locals.slot++)
        {
            locals.ids.set(locals.slot, state.get().daoProposals.get(locals.slot).proposalId);
        }
        for (locals.idx = state.get().members.nextElementIndex(NULL_INDEX);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().members.nextElementIndex(locals.idx))
        {
            locals.member = state.get().members.value(locals.idx);
            locals.eligible = locals.member.amount - locals.member.pending;
            if (locals.eligible == 0)
            {
                continue;
            }
            output.eligibleMembers = output.eligibleMembers + 1;
            output.eligibleStake = output.eligibleStake + locals.eligible;
            for (locals.slot = 0; locals.slot < BITEDAO_MAX_PROPOSALS; locals.slot++)
            {
                locals.proposalId = locals.ids.get(locals.slot);
                if (locals.proposalId == 0 || locals.member.votedProposalId.get(locals.slot) != locals.proposalId)
                {
                    continue;
                }
                locals.choice = locals.member.voteChoice.get(locals.slot);
                if (locals.choice != BITEDAO_VOTE_YES && locals.choice != BITEDAO_VOTE_NO)
                {
                    continue;
                }
                locals.count = output.counts.get(locals.slot);
                if (locals.choice == BITEDAO_VOTE_YES)
                {
                    locals.count.yesVotes = locals.count.yesVotes + 1;
                }
                else
                {
                    locals.count.noVotes = locals.count.noVotes + 1;
                }
                locals.count.voters = locals.count.voters + 1;
                locals.count.voterStake = locals.count.voterStake + locals.eligible;
                output.counts.set(locals.slot, locals.count);
            }
        }
    }

    // Stores the result of a closed proposal in the history ring.
    PRIVATE_PROCEDURE(AddHistory)
    {
        state.mut().history.set(mod(state.get().closedCount, BITEDAO_HISTORY_SIZE), input.entry);
        state.mut().closedCount = state.get().closedCount + 1;
    }

    // Keeps the registry entries of BITEDAO's own settings equal to the current bounds.
    // An entry is written only if it changes (every write marks the state for a new digest).
    PRIVATE_PROCEDURE_WITH_LOCALS(SyncOwnRegistry)
    {
        for (locals.setting = 0; locals.setting <= BITEDAO_SETTING_VOTE_FEE; locals.setting++)
        {
            if (locals.setting == BITEDAO_SETTING_MIN_STAKE)
            {
                locals.bounds.lower = state.get().minStakeLower;
                locals.bounds.upper = state.get().minStakeUpper;
            }
            else if (locals.setting == BITEDAO_SETTING_PROPOSAL_FEE)
            {
                locals.bounds.lower = state.get().proposalFeeLower;
                locals.bounds.upper = state.get().proposalFeeUpper;
            }
            else
            {
                locals.bounds.lower = state.get().voteFeeLower;
                locals.bounds.upper = state.get().voteFeeUpper;
            }
            locals.key = (uint64)SELF_INDEX * BITEDAO_SETTING_KEY_FACTOR + locals.setting;
            if (!state.get().registry.get(locals.key, locals.current)
                || locals.current.lower != locals.bounds.lower || locals.current.upper != locals.bounds.upper)
            {
                state.mut().registry.set(locals.key, locals.bounds);
            }
        }
    }

    // ======================== FUNCTIONS ========================

    // Own settings 0 to 2 of BITEDAO are read from their current values.
    PUBLIC_FUNCTION(GetSetting)
    {
        if (input.contractIndex == SELF_INDEX && input.settingNumber <= BITEDAO_SETTING_VOTE_FEE)
        {
            output.exists = true;
            if (input.settingNumber == BITEDAO_SETTING_MIN_STAKE)
            {
                output.value = state.get().minStake;
            }
            else if (input.settingNumber == BITEDAO_SETTING_PROPOSAL_FEE)
            {
                output.value = state.get().proposalFee;
            }
            else
            {
                output.value = state.get().voteFee;
            }
            return;
        }
        output.exists = state.get().settings.get(
            (uint64)input.contractIndex * BITEDAO_SETTING_KEY_FACTOR + (uint64)input.settingNumber, output.value);
        if (!output.exists)
        {
            output.value = 0;
        }
    }

    PUBLIC_FUNCTION(GetInfo)
    {
        output.memberCount = state.get().members.population();
        output.totalStake = state.get().totalStake;
        output.minStake = state.get().minStake;
        output.proposalFee = state.get().proposalFee;
        output.minStakeLower = state.get().minStakeLower;
        output.minStakeUpper = state.get().minStakeUpper;
        output.proposalFeeLower = state.get().proposalFeeLower;
        output.proposalFeeUpper = state.get().proposalFeeUpper;
        output.stakeQuorumPercent = state.get().stakeQuorumPercent;
        output.walletQuorumPercent = state.get().walletQuorumPercent;
        output.lastProposalId = state.get().lastProposalId;
        output.totalDistributedToMembers = state.get().totalDistributedToMembers;
        output.totalDistributedToShareholders = state.get().totalDistributedToShareholders;
        output.totalBurned = state.get().totalBurned;
        output.voteFee = state.get().voteFee;
        output.voteFeeLower = state.get().voteFeeLower;
        output.voteFeeUpper = state.get().voteFeeUpper;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetRegisteredSettings)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)BITEDAO_MAX_SETTINGS)
        {
            return;
        }
        for (locals.idx = state.get().registry.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().registry.nextElementIndex(locals.idx))
        {
            if (output.count >= BITEDAO_REGISTRY_PAGE)
            {
                return;
            }
            locals.key = state.get().registry.key(locals.idx);
            locals.bounds = state.get().registry.value(locals.idx);
            locals.entry.contractIndex = (uint16)div(locals.key, BITEDAO_SETTING_KEY_FACTOR);
            locals.entry.settingNumber = (uint16)mod(locals.key, BITEDAO_SETTING_KEY_FACTOR);
            locals.entry.lower = locals.bounds.lower;
            locals.entry.upper = locals.bounds.upper;
            locals.entry.hasValue = state.get().settings.get(locals.key, locals.entry.value);
            if (locals.entry.contractIndex == SELF_INDEX && locals.entry.settingNumber <= BITEDAO_SETTING_VOTE_FEE)
            {
                locals.entry.hasValue = true;
                if (locals.entry.settingNumber == BITEDAO_SETTING_MIN_STAKE)
                {
                    locals.entry.value = state.get().minStake;
                }
                else if (locals.entry.settingNumber == BITEDAO_SETTING_PROPOSAL_FEE)
                {
                    locals.entry.value = state.get().proposalFee;
                }
                else
                {
                    locals.entry.value = state.get().voteFee;
                }
            }
            if (!locals.entry.hasValue)
            {
                locals.entry.value = 0;
            }
            output.entries.set(output.count, locals.entry);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetMember)
    {
        output.isMember = state.get().members.get(input.member, locals.member);
        if (!output.isMember)
        {
            return;
        }
        output.amount = locals.member.amount;
        output.pending = locals.member.pending;
        output.votedProposalId = locals.member.votedProposalId;
        output.voteChoice = locals.member.voteChoice;
        output.locked = false;
        for (locals.slot = 0; locals.slot < (sint64)BITEDAO_MAX_PROPOSALS; locals.slot++)
        {
            locals.proposal = state.get().daoProposals.get(locals.slot);
            if (locals.proposal.proposalId != 0
                && (locals.proposal.proposer == input.member
                    || (locals.member.votedProposalId.get(locals.slot) == locals.proposal.proposalId
                        && locals.member.voteChoice.get(locals.slot) != BITEDAO_VOTE_NONE)))
            {
                output.locked = true;
            }
        }
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetProposal)
    {
        setMemory(output, 0);
        CALL(Tally, locals.tallyInput, locals.tallyOutput);
        if (input.slot < BITEDAO_MAX_PROPOSALS)
        {
            output.proposal = state.get().daoProposals.get(input.slot);
            output.active = (output.proposal.proposalId != 0);
            locals.count = locals.tallyOutput.counts.get(input.slot);
            output.voters = locals.count.voters;
            output.voterStake = locals.count.voterStake;
            output.yesVotes = locals.count.yesVotes;
            output.noVotes = locals.count.noVotes;
        }
        output.eligibleMembers = locals.tallyOutput.eligibleMembers;
        output.eligibleStake = locals.tallyOutput.eligibleStake;
    }

    // All proposal slots with their current counts in one call.
    PUBLIC_FUNCTION_WITH_LOCALS(GetProposals)
    {
        CALL(Tally, locals.tallyInput, locals.tallyOutput);
        for (locals.slot = 0; locals.slot < BITEDAO_MAX_PROPOSALS; locals.slot++)
        {
            setMemory(locals.view, 0);
            locals.view.proposal = state.get().daoProposals.get(locals.slot);
            locals.view.active = (locals.view.proposal.proposalId != 0);
            locals.count = locals.tallyOutput.counts.get(locals.slot);
            locals.view.voters = locals.count.voters;
            locals.view.voterStake = locals.count.voterStake;
            locals.view.yesVotes = locals.count.yesVotes;
            locals.view.noVotes = locals.count.noVotes;
            output.proposals.set(locals.slot, locals.view);
        }
        output.eligibleMembers = locals.tallyOutput.eligibleMembers;
        output.eligibleStake = locals.tallyOutput.eligibleStake;
    }

    // Results of the last closed proposals.
    PUBLIC_FUNCTION(GetHistory)
    {
        output.entries = state.get().history;
        output.closedCount = state.get().closedCount;
    }

    // ======================== PROCEDURES ========================

    // Leaving: the management rights of staked BITE go to the contract chosen by the member (normally QX).
    // The whole invocation reward is offered as the fee of that contract; the rest is refunded.
    PUBLIC_PROCEDURE_WITH_LOCALS(TransferShareManagementRights)
    {
        output.transferredNumberOfShares = 0;
        locals.allowed = (input.asset.issuer == state.get().bite.issuer && input.asset.assetName == state.get().bite.assetName
            && input.numberOfShares > 0 && input.newManagingContractIndex != SELF_INDEX && input.newManagingContractIndex < 65536
            && state.get().members.get(qpi.invocator(), locals.member)
            && (uint64)input.numberOfShares <= locals.member.amount);
        if (locals.allowed)
        {
            locals.remaining = locals.member.amount - (uint64)input.numberOfShares;
            if (locals.remaining > 0 && locals.remaining < (uint64)state.get().minStake)
            {
                locals.allowed = false;
            }
        }
        // A member whose own proposal is open, or who voted on an open proposal, stays until it is closed.
        for (locals.slot = 0; locals.allowed && locals.slot < (sint64)BITEDAO_MAX_PROPOSALS; locals.slot++)
        {
            locals.proposal = state.get().daoProposals.get(locals.slot);
            if (locals.proposal.proposalId != 0
                && (locals.proposal.proposer == qpi.invocator()
                    || (locals.member.votedProposalId.get(locals.slot) == locals.proposal.proposalId
                        && locals.member.voteChoice.get(locals.slot) != BITEDAO_VOTE_NONE)))
            {
                locals.allowed = false;
            }
        }
        if (locals.allowed)
        {
            locals.releaseResult = qpi.releaseShares(state.get().bite, qpi.invocator(), qpi.invocator(), input.numberOfShares,
                (uint16)input.newManagingContractIndex, (uint16)input.newManagingContractIndex, qpi.invocationReward());
            if (locals.releaseResult < 0)
            {
                locals.allowed = false;
            }
        }
        if (!locals.allowed)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }
        if (qpi.invocationReward() > locals.releaseResult)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.releaseResult);
        }

        // Leaving removes not yet eligible stake first.
        if (locals.member.pending > (uint64)input.numberOfShares)
        {
            locals.member.pending = locals.member.pending - (uint64)input.numberOfShares;
        }
        else
        {
            locals.member.pending = 0;
        }
        locals.member.amount = locals.remaining;
        if (locals.member.amount == 0)
        {
            state.mut().members.removeByKey(qpi.invocator());
        }
        else
        {
            state.mut().members.replace(qpi.invocator(), locals.member);
        }
        state.mut().totalStake = state.get().totalStake - (uint64)input.numberOfShares;

        locals.logger = Logger{ CONTRACT_INDEX, BITEDAO_LOG_UNSTAKE, qpi.invocator(), 0, input.numberOfShares, locals.remaining, 0 };
        LOG_INFO(locals.logger);
        output.transferredNumberOfShares = input.numberOfShares;
    }

    // Only members propose (contracts cannot be members).
    PUBLIC_PROCEDURE_WITH_LOCALS(SubmitProposal)
    {
        if (!state.get().members.get(qpi.invocator(), locals.member) || locals.member.amount == 0)
        {
            output.returnCode = BITEDAO_ERROR_NOT_MEMBER;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }
        if (locals.member.amount == locals.member.pending)
        {
            // Stake of the current epoch cannot propose yet.
            output.returnCode = BITEDAO_ERROR_NOT_ELIGIBLE;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }
        locals.fee = state.get().proposalFee;
        if (qpi.invocationReward() < locals.fee)
        {
            output.returnCode = BITEDAO_ERROR_INSUFFICIENT_FEE;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        // A general proposal needs its question in the URL. Otherwise only registered settings with a value
        // inside the registered bounds can be proposed.
        if (input.targetContract == BITEDAO_GENERAL_PROPOSAL)
        {
            locals.valid = (input.settingNumber == 0 && input.value == 0 && input.url.get(0) != 0);
        }
        else
        {
            locals.valid = (state.get().registry.get((uint64)input.targetContract * BITEDAO_SETTING_KEY_FACTOR + (uint64)input.settingNumber, locals.bounds)
                && input.value >= locals.bounds.lower && input.value <= locals.bounds.upper);
        }
        if (!locals.valid)
        {
            output.returnCode = BITEDAO_ERROR_INVALID_PROPOSAL;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        // One open proposal per setting (in all slots), a limited number per proposer, a free slot in the own range.
        locals.freeSlot = -1;
        locals.openCount = 0;
        for (locals.slot = 0; locals.slot < (sint64)BITEDAO_MAX_PROPOSALS; locals.slot++)
        {
            locals.proposal = state.get().daoProposals.get(locals.slot);
            if (locals.proposal.proposalId == 0)
            {
                if (locals.freeSlot < 0)
                {
                    locals.freeSlot = locals.slot;
                }
                continue;
            }
            if (input.targetContract != BITEDAO_GENERAL_PROPOSAL
                && locals.proposal.targetContract == input.targetContract && locals.proposal.settingNumber == input.settingNumber)
            {
                output.returnCode = BITEDAO_ERROR_DUPLICATE_PROPOSAL;
                if (qpi.invocationReward() > 0)
                {
                    qpi.transfer(qpi.invocator(), qpi.invocationReward());
                }
                return;
            }
            if (locals.proposal.proposer == qpi.invocator())
            {
                locals.openCount++;
            }
        }
        if (locals.openCount >= BITEDAO_MAX_OPEN_PER_MEMBER)
        {
            output.returnCode = BITEDAO_ERROR_TOO_MANY_PROPOSALS;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }
        if (locals.freeSlot < 0)
        {
            output.returnCode = BITEDAO_ERROR_NO_PROPOSAL_SLOT;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        // The fee is burned, which fills the execution fee reserve of BITEDAO.
        if (locals.fee > 0)
        {
            qpi.burn(locals.fee);
            state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        }
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }

        state.mut().lastProposalId = state.get().lastProposalId + 1;
        locals.proposal.proposer = qpi.invocator();
        locals.proposal.proposalId = state.get().lastProposalId;
        locals.proposal.value = input.value;
        locals.proposal.targetContract = input.targetContract;
        locals.proposal.settingNumber = input.settingNumber;
        locals.proposal.startEpoch = qpi.epoch();
        copyMemory(locals.proposal.url, input.url);
        state.mut().daoProposals.set(locals.freeSlot, locals.proposal);

        output.proposalId = locals.proposal.proposalId;
        output.slot = (uint64)locals.freeSlot;
        output.returnCode = BITEDAO_OK;

        locals.logger.contractIndex = CONTRACT_INDEX;
        locals.logger.type = BITEDAO_LOG_PROPOSAL;
        locals.logger.proposer = qpi.invocator();
        locals.logger.proposalId = locals.proposal.proposalId;
        locals.logger.value = input.value;
        locals.logger.settingKey = (uint64)input.targetContract * BITEDAO_SETTING_KEY_FACTOR + (uint64)input.settingNumber;
        copyMemory(locals.logger.url, input.url);
        LOG_INFO(locals.logger);
    }

    // Voting costs voteFee, which is burned. On any error everything is refunded and the state is not touched.
    PUBLIC_PROCEDURE_WITH_LOCALS(Vote)
    {
        output.returnCode = BITEDAO_OK;
        if (!state.get().members.get(qpi.invocator(), locals.member) || locals.member.amount == 0)
        {
            output.returnCode = BITEDAO_ERROR_NOT_MEMBER;
        }
        else if (qpi.invocationReward() < state.get().voteFee)
        {
            output.returnCode = BITEDAO_ERROR_INSUFFICIENT_FEE;
        }
        else if (input.slot >= BITEDAO_MAX_PROPOSALS)
        {
            output.returnCode = BITEDAO_ERROR_PROPOSAL_NOT_ACTIVE;
        }
        else
        {
            locals.proposal = state.get().daoProposals.get(input.slot);
            if (locals.proposal.proposalId == 0 || locals.proposal.proposalId != input.proposalId
                || qpi.epoch() > locals.proposal.startEpoch + 1)
            {
                output.returnCode = BITEDAO_ERROR_PROPOSAL_NOT_ACTIVE;
            }
            else if (input.choice != BITEDAO_VOTE_YES && input.choice != BITEDAO_VOTE_NO)
            {
                output.returnCode = BITEDAO_ERROR_INVALID_VOTE;
            }
            else if (locals.member.amount == locals.member.pending)
            {
                // Stake of the current epoch cannot vote yet.
                output.returnCode = BITEDAO_ERROR_NOT_ELIGIBLE;
            }
        }
        if (output.returnCode != BITEDAO_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        qpi.burn(state.get().voteFee);
        state.mut().totalBurned = state.get().totalBurned + (uint64)state.get().voteFee;
        if (qpi.invocationReward() > state.get().voteFee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - state.get().voteFee);
        }

        locals.member.votedProposalId.set(input.slot, input.proposalId);
        locals.member.voteChoice.set(input.slot, input.choice);
        state.mut().members.replace(qpi.invocator(), locals.member);

        locals.logger = Logger{ CONTRACT_INDEX, BITEDAO_LOG_VOTE, qpi.invocator(), input.proposalId, (sint64)input.choice, input.slot, 0 };
        LOG_INFO(locals.logger);
        output.returnCode = BITEDAO_OK;
    }

    // Called by another contract to open one of its own settings to the DAO, or to update or remove it.
    PUBLIC_PROCEDURE_WITH_LOCALS(RegisterSetting)
    {
        if (qpi.invocationReward() > 0)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward());
        }
        locals.contractIndex = qpi.invocator().u64._0;
        if (!qpi.isContractId(qpi.invocator()) || locals.contractIndex == 0 || locals.contractIndex == SELF_INDEX)
        {
            output.returnCode = BITEDAO_ERROR_NOT_CONTRACT;
            return;
        }
        if (input.settingNumber >= BITEDAO_MAX_SETTINGS_PER_CONTRACT)
        {
            output.returnCode = BITEDAO_ERROR_INVALID_REGISTRATION;
            return;
        }
        locals.key = locals.contractIndex * BITEDAO_SETTING_KEY_FACTOR + (uint64)input.settingNumber;

        // Removing a registration also removes its stored decision.
        if (input.lower > input.upper)
        {
            if (!state.get().registry.get(locals.key, locals.bounds))
            {
                output.returnCode = BITEDAO_ERROR_NOT_REGISTERED;
                return;
            }
            state.mut().registry.removeByKey(locals.key);
            state.mut().settings.removeByKey(locals.key);
            locals.logger = SettingLogger{ CONTRACT_INDEX, BITEDAO_LOG_UNREGISTER, qpi.invocator(), locals.key, 0, 0, 0 };
            LOG_INFO(locals.logger);
            output.returnCode = BITEDAO_OK;
            return;
        }

        // Re-registering with the same bounds is a no-op, so it is cheap to call every epoch.
        if (state.get().registry.get(locals.key, locals.bounds) && locals.bounds.lower == input.lower && locals.bounds.upper == input.upper)
        {
            output.returnCode = BITEDAO_OK;
            return;
        }
        locals.bounds.lower = input.lower;
        locals.bounds.upper = input.upper;
        if (state.mut().registry.set(locals.key, locals.bounds) == NULL_INDEX)
        {
            output.returnCode = BITEDAO_ERROR_REGISTRY_FULL;
            return;
        }
        // A stored decision outside the new bounds is removed, so it cannot come back if the bounds widen again.
        if (state.get().settings.get(locals.key, locals.decision)
            && (locals.decision < input.lower || locals.decision > input.upper))
        {
            state.mut().settings.removeByKey(locals.key);
        }
        locals.logger = SettingLogger{ CONTRACT_INDEX, BITEDAO_LOG_REGISTER, qpi.invocator(), locals.key, input.lower, input.upper, 0 };
        LOG_INFO(locals.logger);
        output.returnCode = BITEDAO_OK;
    }

    // ======================== SHAREHOLDER PROPOSALS ========================

    IMPLEMENT_FinalizeShareholderStateVarProposals()
    {
        // Invalid values are ignored. After a bound change the current value is moved into the new bounds.
        // Values outside the absolute limits are ignored. A bound moved past the other bound moves that one too,
        // so two decisions of the same epoch give the same result in any order.
        switch (input.proposal.data.variableOptions.variable)
        {
        case BITEDAO_SH_VAR_MIN_STAKE_LOWER:
        case BITEDAO_SH_VAR_MIN_STAKE_UPPER:
            if (input.acceptedValue >= BITEDAO_ABSOLUTE_MIN_STAKE && input.acceptedValue <= BITEDAO_ABSOLUTE_MAX_MIN_STAKE)
            {
                if (input.proposal.data.variableOptions.variable == BITEDAO_SH_VAR_MIN_STAKE_LOWER)
                {
                    if (state.get().minStakeLower != input.acceptedValue)
                    {
                        state.mut().minStakeLower = input.acceptedValue;
                    }
                    if (state.get().minStakeUpper < input.acceptedValue)
                    {
                        if (state.get().minStakeUpper != input.acceptedValue)
                        {
                            state.mut().minStakeUpper = input.acceptedValue;
                        }
                    }
                }
                else
                {
                    if (state.get().minStakeUpper != input.acceptedValue)
                    {
                        state.mut().minStakeUpper = input.acceptedValue;
                    }
                    if (state.get().minStakeLower > input.acceptedValue)
                    {
                        if (state.get().minStakeLower != input.acceptedValue)
                        {
                            state.mut().minStakeLower = input.acceptedValue;
                        }
                    }
                }
            }
            break;
        case BITEDAO_SH_VAR_PROPOSAL_FEE_LOWER:
        case BITEDAO_SH_VAR_PROPOSAL_FEE_UPPER:
            if (input.acceptedValue >= BITEDAO_ABSOLUTE_MIN_PROPOSAL_FEE && input.acceptedValue <= BITEDAO_ABSOLUTE_MAX_PROPOSAL_FEE)
            {
                if (input.proposal.data.variableOptions.variable == BITEDAO_SH_VAR_PROPOSAL_FEE_LOWER)
                {
                    if (state.get().proposalFeeLower != input.acceptedValue)
                    {
                        state.mut().proposalFeeLower = input.acceptedValue;
                    }
                    if (state.get().proposalFeeUpper < input.acceptedValue)
                    {
                        if (state.get().proposalFeeUpper != input.acceptedValue)
                        {
                            state.mut().proposalFeeUpper = input.acceptedValue;
                        }
                    }
                }
                else
                {
                    if (state.get().proposalFeeUpper != input.acceptedValue)
                    {
                        state.mut().proposalFeeUpper = input.acceptedValue;
                    }
                    if (state.get().proposalFeeLower > input.acceptedValue)
                    {
                        if (state.get().proposalFeeLower != input.acceptedValue)
                        {
                            state.mut().proposalFeeLower = input.acceptedValue;
                        }
                    }
                }
            }
            break;
        case BITEDAO_SH_VAR_VOTE_FEE_LOWER:
        case BITEDAO_SH_VAR_VOTE_FEE_UPPER:
            if (input.acceptedValue >= BITEDAO_ABSOLUTE_MIN_VOTE_FEE && input.acceptedValue <= BITEDAO_ABSOLUTE_MAX_VOTE_FEE)
            {
                if (input.proposal.data.variableOptions.variable == BITEDAO_SH_VAR_VOTE_FEE_LOWER)
                {
                    if (state.get().voteFeeLower != input.acceptedValue)
                    {
                        state.mut().voteFeeLower = input.acceptedValue;
                    }
                    if (state.get().voteFeeUpper < input.acceptedValue)
                    {
                        if (state.get().voteFeeUpper != input.acceptedValue)
                        {
                            state.mut().voteFeeUpper = input.acceptedValue;
                        }
                    }
                }
                else
                {
                    if (state.get().voteFeeUpper != input.acceptedValue)
                    {
                        state.mut().voteFeeUpper = input.acceptedValue;
                    }
                    if (state.get().voteFeeLower > input.acceptedValue)
                    {
                        if (state.get().voteFeeLower != input.acceptedValue)
                        {
                            state.mut().voteFeeLower = input.acceptedValue;
                        }
                    }
                }
            }
            break;
        case BITEDAO_SH_VAR_STAKE_QUORUM:
            if (input.acceptedValue >= BITEDAO_MIN_QUORUM_PERCENT && input.acceptedValue <= BITEDAO_MAX_QUORUM_PERCENT)
            {
                if (state.get().stakeQuorumPercent != input.acceptedValue)
                {
                    state.mut().stakeQuorumPercent = input.acceptedValue;
                }
            }
            break;
        case BITEDAO_SH_VAR_WALLET_QUORUM:
            if (input.acceptedValue >= BITEDAO_MIN_QUORUM_PERCENT && input.acceptedValue <= BITEDAO_MAX_QUORUM_PERCENT)
            {
                if (state.get().walletQuorumPercent != input.acceptedValue)
                {
                    state.mut().walletQuorumPercent = input.acceptedValue;
                }
            }
            break;
        }

        if (state.get().minStake < state.get().minStakeLower)
        {
            state.mut().minStake = state.get().minStakeLower;
        }
        if (state.get().minStake > state.get().minStakeUpper)
        {
            state.mut().minStake = state.get().minStakeUpper;
        }
        if (state.get().proposalFee < state.get().proposalFeeLower)
        {
            state.mut().proposalFee = state.get().proposalFeeLower;
        }
        if (state.get().proposalFee > state.get().proposalFeeUpper)
        {
            state.mut().proposalFee = state.get().proposalFeeUpper;
        }
        if (state.get().voteFee < state.get().voteFeeLower)
        {
            state.mut().voteFee = state.get().voteFeeLower;
        }
        if (state.get().voteFee > state.get().voteFeeUpper)
        {
            state.mut().voteFee = state.get().voteFeeUpper;
        }
        CALL(SyncOwnRegistry, output, output); // both NoData
    }

    IMPLEMENT_DEFAULT_SHAREHOLDER_PROPOSAL_VOTING(BITEDAO_SH_VAR_COUNT, BITEDAO_SHAREHOLDER_PROPOSAL_FEE)

    // ======================== REGISTRATION ========================

    REGISTER_USER_FUNCTIONS_AND_PROCEDURES()
    {
        REGISTER_USER_FUNCTION(GetSetting, 1);
        REGISTER_USER_FUNCTION(GetInfo, 2);
        REGISTER_USER_FUNCTION(GetMember, 3);
        REGISTER_USER_FUNCTION(GetProposal, 4);
        REGISTER_USER_FUNCTION(GetRegisteredSettings, 5);
        REGISTER_USER_FUNCTION(GetProposals, 6);
        REGISTER_USER_FUNCTION(GetHistory, 7);

        REGISTER_USER_PROCEDURE(TransferShareManagementRights, 1);
        REGISTER_USER_PROCEDURE(SubmitProposal, 2);
        REGISTER_USER_PROCEDURE(Vote, 3);
        REGISTER_USER_PROCEDURE(RegisterSetting, 4);

        REGISTER_SHAREHOLDER_PROPOSAL_VOTING();
    }

    // ======================== SYSTEM PROCEDURES ========================

    struct INITIALIZE_locals
    {
        SyncOwnRegistry_input syncInput;
        SyncOwnRegistry_output syncOutput;
    };

    INITIALIZE_WITH_LOCALS()
    {
        state.mut().bite.assetName = BITEDAO_BITE_ASSET_NAME;
        state.mut().bite.issuer = ID(
            _B, _I, _T, _E, _O, _F, _Q, _I,
            _W, _B, _J, _X, _Q, _D, _V, _L,
            _D, _F, _R, _X, _Y, _J, _G, _Y,
            _N, _H, _G, _A, _X, _V, _B, _T,
            _C, _Y, _D, _I, _M, _D, _L, _L,
            _E, _C, _F, _F, _B, _E, _U, _O,
            _M, _O, _Y, _K, _E, _N, _N, _B
        );

        state.mut().minStake = BITEDAO_DEFAULT_MIN_STAKE;
        state.mut().proposalFee = BITEDAO_DEFAULT_PROPOSAL_FEE;
        state.mut().minStakeLower = BITEDAO_DEFAULT_MIN_STAKE_LOWER;
        state.mut().minStakeUpper = BITEDAO_DEFAULT_MIN_STAKE_UPPER;
        state.mut().proposalFeeLower = BITEDAO_DEFAULT_PROPOSAL_FEE_LOWER;
        state.mut().proposalFeeUpper = BITEDAO_DEFAULT_PROPOSAL_FEE_UPPER;
        state.mut().voteFee = BITEDAO_DEFAULT_VOTE_FEE;
        state.mut().voteFeeLower = BITEDAO_DEFAULT_VOTE_FEE_LOWER;
        state.mut().voteFeeUpper = BITEDAO_DEFAULT_VOTE_FEE_UPPER;
        state.mut().stakeQuorumPercent = BITEDAO_DEFAULT_STAKE_QUORUM_PERCENT;
        state.mut().walletQuorumPercent = BITEDAO_DEFAULT_WALLET_QUORUM_PERCENT;
        CALL(SyncOwnRegistry, locals.syncInput, locals.syncOutput);
    }

    struct END_EPOCH_locals
    {
        sint64 slot;
        DaoProposal proposal;
        DaoProposal emptyProposal;
        Tally_input tallyInput;
        Tally_output tallyOutput;
        SlotCount count;
        SettingBounds bounds;
        bit passed;
        bit tallied;
        AddHistory_input historyInput;
        AddHistory_output historyOutput;

        Entity entity;
        sint64 balance;
        uint64 revenue;
        uint64 toShareholders;
        DistributionLogger distributionLogger;
        uint64 memberPart;
        uint64 shareholderPart;
        uint64 perShare;
        uint64 eligibleTotal;
        uint64 eligible;
        uint64 reward;
        uint64 paidToMembers;
        sint64 idx;
        id memberId;
        Member member;
        Logger logger;
    };

    END_EPOCH_WITH_LOCALS()
    {
        // ---- Close DAO proposals whose voting period has ended (with the rules of the voting period) ----
        locals.tallied = false;
        for (locals.slot = 0; locals.slot < (sint64)BITEDAO_MAX_PROPOSALS; locals.slot++)
        {
            locals.proposal = state.get().daoProposals.get(locals.slot);
            if (locals.proposal.proposalId == 0 || qpi.epoch() < locals.proposal.startEpoch + 1)
            {
                continue;
            }

            // One pass over the members counts all slots; votes do not change while closing.
            if (!locals.tallied)
            {
                CALL(Tally, locals.tallyInput, locals.tallyOutput);
                locals.tallied = true;
            }
            locals.count = locals.tallyOutput.counts.get(locals.slot);

            locals.passed = (locals.tallyOutput.eligibleMembers > 0
                && locals.tallyOutput.eligibleStake > 0
                && (uint128)locals.count.voterStake * (uint128)100ULL >= (uint128)locals.tallyOutput.eligibleStake * (uint128)(uint64)state.get().stakeQuorumPercent
                && locals.count.voters * 100 >= locals.tallyOutput.eligibleMembers * (uint64)state.get().walletQuorumPercent
                && locals.count.yesVotes > locals.count.noVotes
                && (locals.proposal.targetContract == BITEDAO_GENERAL_PROPOSAL
                    || (state.get().registry.get((uint64)locals.proposal.targetContract * BITEDAO_SETTING_KEY_FACTOR + (uint64)locals.proposal.settingNumber, locals.bounds)
                        && locals.proposal.value >= locals.bounds.lower && locals.proposal.value <= locals.bounds.upper)));

            state.mut().daoProposals.set(locals.slot, locals.emptyProposal);
            locals.historyInput.entry.proposal = locals.proposal;
            locals.historyInput.entry.voters = locals.count.voters;
            locals.historyInput.entry.voterStake = locals.count.voterStake;
            locals.historyInput.entry.yesVotes = locals.count.yesVotes;
            locals.historyInput.entry.noVotes = locals.count.noVotes;
            locals.historyInput.entry.eligibleMembers = locals.tallyOutput.eligibleMembers;
            locals.historyInput.entry.eligibleStake = locals.tallyOutput.eligibleStake;
            locals.historyInput.entry.closedEpoch = qpi.epoch();
            locals.historyInput.entry.result = locals.passed ? BITEDAO_RESULT_PASSED : BITEDAO_RESULT_REJECTED;
            CALL(AddHistory, locals.historyInput, locals.historyOutput);

            locals.logger = Logger{ CONTRACT_INDEX, locals.passed ? BITEDAO_LOG_PROPOSAL_PASSED : BITEDAO_LOG_PROPOSAL_REJECTED,
                locals.proposal.proposer, locals.proposal.proposalId, locals.proposal.value, locals.count.voters, 0 };
            LOG_INFO(locals.logger);

            // A general proposal changes no setting; its result is in the history and the log.
            if (locals.passed && locals.proposal.targetContract != BITEDAO_GENERAL_PROPOSAL)
            {
                state.mut().settings.set((uint64)locals.proposal.targetContract * BITEDAO_SETTING_KEY_FACTOR + (uint64)locals.proposal.settingNumber,
                    locals.proposal.value);

                // Settings of BITEDAO itself (the registered bounds are the current own bounds).
                if (locals.proposal.targetContract == SELF_INDEX)
                {
                    if (locals.proposal.settingNumber == BITEDAO_SETTING_MIN_STAKE)
                    {
                        state.mut().minStake = locals.proposal.value;
                    }
                    else if (locals.proposal.settingNumber == BITEDAO_SETTING_PROPOSAL_FEE)
                    {
                        state.mut().proposalFee = locals.proposal.value;
                    }
                    else if (locals.proposal.settingNumber == BITEDAO_SETTING_VOTE_FEE)
                    {
                        state.mut().voteFee = locals.proposal.value;
                    }
                }
            }
        }

        // ---- Shareholder proposals (bounds and quorums), after the count ----
        CALL(FinalizeShareholderStateVarProposals, input, output);

        // ---- Revenue distribution of the whole QU balance ----
        qpi.getEntity(SELF, locals.entity);
        locals.balance = locals.entity.incomingAmount - locals.entity.outgoingAmount;
        if (locals.balance > 0)
        {
            locals.revenue = (uint64)locals.balance;
            locals.toShareholders = 0;
            locals.memberPart = div((uint128)(uint64)locals.balance * (uint128)BITEDAO_MEMBER_PERCENT, (uint128)100ULL).low;
            locals.shareholderPart = div((uint128)(uint64)locals.balance * (uint128)BITEDAO_SHAREHOLDER_PERCENT, (uint128)100ULL).low;

            // 15 percent to the 676 BITEDAO shares
            locals.perShare = div(locals.shareholderPart, (uint64)NUMBER_OF_COMPUTORS);
            if (locals.perShare > 0)
            {
                if (qpi.distributeDividends((sint64)locals.perShare))
                {
                    // Only what left the contract counts: the dividend of shares owned by BITEDAO itself comes back
                    // to the balance and is burned below.
                    qpi.getEntity(SELF, locals.entity);
                    locals.toShareholders = locals.revenue - (uint64)(locals.entity.incomingAmount - locals.entity.outgoingAmount);
                    state.mut().totalDistributedToShareholders = state.get().totalDistributedToShareholders + locals.toShareholders;
                }
            }

            // 70 percent to members by eligible stake (stake older than this epoch)
            locals.eligibleTotal = 0;
            for (locals.idx = state.get().members.nextElementIndex(NULL_INDEX);
                 locals.idx != NULL_INDEX;
                 locals.idx = state.get().members.nextElementIndex(locals.idx))
            {
                locals.member = state.get().members.value(locals.idx);
                locals.eligibleTotal = locals.eligibleTotal + (locals.member.amount - locals.member.pending);
            }

            locals.paidToMembers = 0;
            if (locals.eligibleTotal > 0 && locals.memberPart > 0)
            {
                for (locals.idx = state.get().members.nextElementIndex(NULL_INDEX);
                     locals.idx != NULL_INDEX;
                     locals.idx = state.get().members.nextElementIndex(locals.idx))
                {
                    locals.member = state.get().members.value(locals.idx);
                    locals.eligible = locals.member.amount - locals.member.pending;
                    if (locals.eligible == 0)
                    {
                        continue;
                    }
                    locals.reward = div((uint128)locals.memberPart * (uint128)locals.eligible, (uint128)locals.eligibleTotal).low;
                    // Only transfers that happened count; anything not paid stays in the balance and is burned below.
                    if (locals.reward > 0 && qpi.transfer(state.get().members.key(locals.idx), (sint64)locals.reward) >= 0)
                    {
                        locals.paidToMembers = locals.paidToMembers + locals.reward;
                    }
                }
            }
            state.mut().totalDistributedToMembers = state.get().totalDistributedToMembers + locals.paidToMembers;

            // Burn share, remainders and undistributable amounts are burned (fills the execution fee reserve).
            qpi.getEntity(SELF, locals.entity);
            locals.balance = locals.entity.incomingAmount - locals.entity.outgoingAmount;
            if (locals.balance > 0)
            {
                qpi.burn(locals.balance);
                state.mut().totalBurned = state.get().totalBurned + (uint64)locals.balance;
            }
            else
            {
                locals.balance = 0;
            }

            locals.distributionLogger = DistributionLogger{ CONTRACT_INDEX, BITEDAO_LOG_DISTRIBUTION, locals.revenue, locals.toShareholders,
                locals.paidToMembers, (uint64)locals.balance, 0 };
            LOG_INFO(locals.distributionLogger);
        }

        // ---- Stake of this epoch becomes eligible for the next distribution ----
        for (locals.idx = state.get().members.nextElementIndex(NULL_INDEX);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().members.nextElementIndex(locals.idx))
        {
            locals.member = state.get().members.value(locals.idx);
            if (locals.member.pending > 0)
            {
                locals.memberId = state.get().members.key(locals.idx);
                locals.member.pending = 0;
                state.mut().members.replace(locals.memberId, locals.member);
            }
        }

        // Writing to the state marks it for a new digest, so the maps are touched only if they need cleanup.
        if (state.get().members.needsCleanup())
        {
            state.mut().members.cleanup();
        }
        if (state.get().registry.needsCleanup())
        {
            state.mut().registry.cleanup();
        }
        if (state.get().settings.needsCleanup())
        {
            state.mut().settings.cleanup();
        }
    }

    // ======================== STAKING CALLBACKS ========================

    struct PRE_ACQUIRE_SHARES_locals
    {
        Member member;
        uint64 existing;
    };

    // Accept BITE management rights from QX only (QX TransferShareManagementRights), from wallets only.
    // Contracts cannot be members: paying their revenue share would run their code in BITEDAO's END_EPOCH.
    PRE_ACQUIRE_SHARES_WITH_LOCALS()
    {
        output.allowTransfer = false;
        output.requestedFee = 0;
        if (qpi.isContractId(input.owner))
        {
            return;
        }
        if (input.asset.assetName != state.get().bite.assetName || input.asset.issuer != state.get().bite.issuer
            || input.otherContractIndex != BITEDAO_QX_CONTRACT_INDEX || input.owner != input.possessor || input.numberOfShares <= 0)
        {
            return;
        }
        locals.existing = 0;
        if (state.get().members.get(input.owner, locals.member))
        {
            locals.existing = locals.member.amount;
        }
        else if (state.get().members.population() >= BITEDAO_MAX_MEMBERS)
        {
            return;
        }
        if (locals.existing + (uint64)input.numberOfShares < (uint64)state.get().minStake)
        {
            return;
        }
        output.allowTransfer = true;
    }

    struct POST_ACQUIRE_SHARES_locals
    {
        Member member;
        Logger logger;
    };

    POST_ACQUIRE_SHARES_WITH_LOCALS()
    {
        if (input.asset.assetName != state.get().bite.assetName || input.asset.issuer != state.get().bite.issuer
            || input.numberOfShares <= 0)
        {
            return;
        }
        if (!state.get().members.get(input.owner, locals.member))
        {
            setMemory(locals.member, 0);
        }
        locals.member.amount = locals.member.amount + (uint64)input.numberOfShares;
        locals.member.pending = locals.member.pending + (uint64)input.numberOfShares;
        state.mut().members.set(input.owner, locals.member);
        state.mut().totalStake = state.get().totalStake + (uint64)input.numberOfShares;

        locals.logger = Logger{ CONTRACT_INDEX, BITEDAO_LOG_STAKE, input.owner, 0, input.numberOfShares, locals.member.amount, 0 };
        LOG_INFO(locals.logger);
    }
};
