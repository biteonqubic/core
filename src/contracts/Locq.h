using namespace QPI;

// ============================================================================
// LOCQ - time locks for QU, QX tokens and contract shares
//
// Locking:
//   QU: LockQu with amount + fee as invocation reward. The QU stays in LOCQ.
//   Shares (QX tokens, contract shares): two steps, like MsVault.
//     1. The holder transfers the management rights of the shares to LOCQ
//        (QX procedure TransferShareManagementRights). The shares stay in the
//        holder wallet.
//     2. LockShares binds an amount of these "free" shares to a new lock.
//   Free shares (managed by LOCQ, not bound to a lock) can leave LOCQ at any time
//   with the common TransferShareManagementRights procedure (same name and layout
//   as in QX), to QX or any other contract. Locked shares never leave. Shares stay
//   in the locker wallet during the lock, so dividends and votes stay with the locker.
//
// A lock has one recipient, a start epoch and an end epoch. At the end of each
// epoch from start to end (both included) an equal part is sent to the
// recipient; the remainder of the division goes with the last part. There is
// no early unlock. Unlocked shares reach the recipient managed by LOCQ as free
// shares; the recipient moves them on with TransferShareManagementRights.
//
// Fee: feePerEpoch * (endEpoch - current epoch + 1), paid when locking.
// Minimum: minQu for QU locks, minSupplyPermille of the current supply for
// shares. The current supply is the sum of all existing shares, so properly
// burned shares are not counted.
//
// Settings (fee, minimum QU, minimum permille) are changed by BITEDAO inside
// bounds kept here. The bounds are changed by LOCQ shareholders with the
// standard shareholder proposals. LOCQ registers its settings in BITEDAO and
// reads the decisions at the beginning of every epoch.
//
// Revenue (END_EPOCH, QU balance minus locked QU): 25 percent burned,
// 50 percent LOCQ shareholders, 25 percent BITEDAO. Remainders are burned.
//
// Statistics per asset (QU included) are kept up to date: locked amount,
// number of locks, number of different lockers and recipients.
// ============================================================================

constexpr uint64 LOCQ_ASSET_NAME = 1363365708ULL; // "LOCQ", contract shares

constexpr uint64 LOCQ_MAX_LOCKS = 4096;
constexpr uint64 LOCQ_MAX_PARTICIPANTS = 8192; // every lock adds at most one locker and one recipient entry
// Hash map sizes: twice the maximum entries, so the maps stay at most half full and lookups stay fast.
constexpr uint64 LOCQ_LOCK_SLOTS = 8192;
constexpr uint64 LOCQ_PARTICIPANT_SLOTS = 16384;
constexpr uint64 LOCQ_PAGE = 32;
constexpr uint64 LOCQ_SCHEDULE_EPOCHS = 64;
// Latest end epoch: paging the schedule (fromEpoch + 64) must not pass the uint16 epoch range.
constexpr uint16 LOCQ_MAX_END_EPOCH = 65535 - LOCQ_SCHEDULE_EPOCHS;

// Revenue split in percent (fixed, nobody can change it)
constexpr uint64 LOCQ_BURN_PERCENT = 25;
constexpr uint64 LOCQ_SHAREHOLDER_PERCENT = 50;
constexpr uint64 LOCQ_DAO_PERCENT = 25;
static_assert(LOCQ_BURN_PERCENT + LOCQ_SHAREHOLDER_PERCENT + LOCQ_DAO_PERCENT == 100);

// Defaults and default bounds
constexpr sint64 LOCQ_DEFAULT_FEE_PER_EPOCH = 10000000LL;
constexpr sint64 LOCQ_DEFAULT_FEE_LOWER = 1000000LL;
constexpr sint64 LOCQ_DEFAULT_FEE_UPPER = 100000000LL;
constexpr sint64 LOCQ_DEFAULT_MIN_QU = 10000000000LL;
constexpr sint64 LOCQ_DEFAULT_MIN_QU_LOWER = 1000000000LL;
constexpr sint64 LOCQ_DEFAULT_MIN_QU_UPPER = 100000000000LL;
constexpr sint64 LOCQ_DEFAULT_MIN_PERMILLE = 50;  // 5 percent of the current supply
constexpr sint64 LOCQ_DEFAULT_MIN_PERMILLE_LOWER = 10;
constexpr sint64 LOCQ_DEFAULT_MIN_PERMILLE_UPPER = 200;

// Hard limits for the bounds
constexpr sint64 LOCQ_ABSOLUTE_MIN_FEE = 100000LL;
constexpr sint64 LOCQ_ABSOLUTE_MAX_FEE = 1000000000000LL; // fee * epochs (at most 65471) stays far inside sint64
constexpr sint64 LOCQ_ABSOLUTE_MIN_QU = 100000000LL;
constexpr sint64 LOCQ_ABSOLUTE_MAX_QU = 1000000000000000LL;
constexpr sint64 LOCQ_ABSOLUTE_MIN_PERMILLE = 1;
constexpr sint64 LOCQ_ABSOLUTE_MAX_PERMILLE = 1000;
constexpr sint64 LOCQ_SHAREHOLDER_PROPOSAL_FEE = 100LL;

// Settings in BITEDAO (contract index of LOCQ, setting number)
constexpr uint16 LOCQ_SETTING_FEE_PER_EPOCH = 0;
constexpr uint16 LOCQ_SETTING_MIN_QU = 1;
constexpr uint16 LOCQ_SETTING_MIN_PERMILLE = 2;
constexpr uint16 LOCQ_SETTING_COUNT = 3;

// Shareholder proposal variables
constexpr uint64 LOCQ_SH_VAR_FEE_LOWER = 0;
constexpr uint64 LOCQ_SH_VAR_FEE_UPPER = 1;
constexpr uint64 LOCQ_SH_VAR_MIN_QU_LOWER = 2;
constexpr uint64 LOCQ_SH_VAR_MIN_QU_UPPER = 3;
constexpr uint64 LOCQ_SH_VAR_MIN_PERMILLE_LOWER = 4;
constexpr uint64 LOCQ_SH_VAR_MIN_PERMILLE_UPPER = 5;
constexpr uint64 LOCQ_SH_VAR_COUNT = 6;

// Participant roles
constexpr uint64 LOCQ_ROLE_LOCKER = 0;
constexpr uint64 LOCQ_ROLE_RECIPIENT = 1;

// Return codes
constexpr uint8 LOCQ_OK = 0;
constexpr uint8 LOCQ_ERROR_INVALID_INPUT = 1;
constexpr uint8 LOCQ_ERROR_INSUFFICIENT_FEE = 2;
constexpr uint8 LOCQ_ERROR_BELOW_MINIMUM = 3;
constexpr uint8 LOCQ_ERROR_NOT_ENOUGH_FREE_SHARES = 4;
constexpr uint8 LOCQ_ERROR_CAPACITY_FULL = 5;
constexpr uint8 LOCQ_ERROR_TRANSFER_RUNNING = 6; // LockShares called while a contract moves shares out of LOCQ

// Log message types
constexpr uint32 LOCQ_LOG_CREATED = 1;
constexpr uint32 LOCQ_LOG_UNLOCKED = 2;
constexpr uint32 LOCQ_LOG_FINISHED = 3;
constexpr uint32 LOCQ_LOG_UNLOCK_FAILED = 4;
constexpr uint32 LOCQ_LOG_RELEASED = 5;
constexpr uint32 LOCQ_LOG_DISTRIBUTION = 6;

struct LOCQ2
{
};

struct LOCQ : public ContractBase
{
public:
    DEFINE_SHAREHOLDER_PROPOSAL_TYPES(8, LOCQ_ASSET_NAME);

    // QU is the asset with issuer NULL_ID and asset name 0.
    struct LockAssetKey
    {
        id issuer;
        uint64 assetName;
        bool operator==(const LockAssetKey& o) const { return issuer == o.issuer && assetName == o.assetName; }
        bool operator!=(const LockAssetKey& o) const { return issuer != o.issuer || assetName != o.assetName; }
    };

    // Hashed with K12 into the id key of the participants map.
    struct ParticipantKey
    {
        id wallet;
        id issuer;
        uint64 assetName;
        uint64 role;
    };

    struct Participant
    {
        uint64 amount; // still locked amount in the locks of this wallet, asset and role
        uint64 locks;  // number of active locks of this wallet, asset and role
    };

    struct AssetStats
    {
        uint64 totalLocked;
        uint64 lockCount;
        uint64 uniqueLockers;
        uint64 uniqueRecipients;
    };

    struct LockData
    {
        id locker;
        id recipient;
        id issuer;          // NULL_ID for QU and contract shares
        uint64 assetName;   // 0 for QU
        uint64 amount;      // locked amount at creation
        uint64 remaining;   // not yet unlocked
        uint16 startEpoch;
        uint16 endEpoch;
    };

    struct LockView
    {
        LockData lock;
        uint64 lockId;
    };

    struct AssetView
    {
        LockAssetKey asset;
        AssetStats stats;
    };

    struct Logger
    {
        uint32 contractIndex;
        uint32 type;
        id who;
        uint64 lockId;
        sint64 amount;
        uint64 extra;
        sint8 _terminator;
    };

    struct CreatedLogger
    {
        uint32 contractIndex;
        uint32 type;
        uint64 lockId;
        LockData lock;
        sint64 fee;
        sint8 _terminator;
    };

    struct ReleasedLogger
    {
        uint32 contractIndex;
        uint32 type;
        id wallet;
        id issuer;
        uint64 assetName;
        sint64 numberOfShares;
        sint8 _terminator;
    };

    struct DistributionLogger
    {
        uint32 contractIndex;
        uint32 type;
        uint64 revenue;        // QU balance minus locked QU
        uint64 toShareholders;
        uint64 toDao;
        uint64 burned;
        sint8 _terminator;
    };

    struct StateData
    {
        HashMap<uint64, LockData, LOCQ_LOCK_SLOTS> locks;
        uint64 lastLockId;
        uint64 totalLockedQu;

        HashMap<LockAssetKey, AssetStats, LOCQ_LOCK_SLOTS> assetStats;
        HashMap<id, Participant, LOCQ_PARTICIPANT_SLOTS> participants;

        // settings, changed by BITEDAO decisions
        sint64 feePerEpoch;
        sint64 minQu;
        sint64 minPermille;

        // bounds, changed by shareholder proposals
        sint64 feeLower;
        sint64 feeUpper;
        sint64 minQuLower;
        sint64 minQuUpper;
        sint64 minPermilleLower;
        sint64 minPermilleUpper;

        // statistics
        uint64 totalFees;
        uint64 totalDistributedToShareholders;
        uint64 totalSentToDao;
        uint64 totalBurned;

        // True while TransferShareManagementRights called by a contract runs qpi.releaseShares. The destination
        // contract's PRE_ACQUIRE_SHARES runs before the shares leave; a LockShares call from there would lock
        // shares that leave right after. Set only for contract callers: a wallet's shares cannot be locked by
        // anybody else, so wallet exits never write the state.
        bit releasingForContract;

        // shareholder proposal storage (name required by the QPI macros)
        ProposalVotingT proposals;
    };

    // ======================== INPUT / OUTPUT ========================

    struct GetInfo_input
    {
    };
    struct GetInfo_output
    {
        sint64 feePerEpoch;
        sint64 minQu;
        sint64 minPermille;
        sint64 feeLower;
        sint64 feeUpper;
        sint64 minQuLower;
        sint64 minQuUpper;
        sint64 minPermilleLower;
        sint64 minPermilleUpper;
        uint64 lockCount;
        uint64 assetCount;
        uint64 lastLockId;
        uint64 totalLockedQu;
        uint64 totalFees;
        uint64 totalDistributedToShareholders;
        uint64 totalSentToDao;
        uint64 totalBurned;
    };

    struct GetLock_input
    {
        uint64 lockId;
    };
    struct GetLock_output
    {
        LockData lock;
        bit exists;
    };

    struct GetLocks_input
    {
        sint64 afterIndex; // NULL_INDEX for the first page, else nextIndex of the previous page
    };
    struct GetLocks_output
    {
        Array<LockView, LOCQ_PAGE> locks;
        uint64 count;
        sint64 nextIndex; // NULL_INDEX if this is the last page
    };
    struct GetLocks_locals
    {
        sint64 idx;
        LockView view;
    };

    struct GetLocksOf_input
    {
        id wallet;
        sint64 afterIndex;
    };
    struct GetLocksOf_output
    {
        Array<LockView, LOCQ_PAGE> locks; // locks where wallet is the locker or the recipient
        uint64 count;
        sint64 nextIndex;
    };
    struct GetLocksOf_locals
    {
        sint64 idx;
        LockView view;
    };

    struct GetAssetStats_input
    {
        Asset asset; // issuer NULL_ID and asset name 0 for QU
    };
    struct GetAssetStats_output
    {
        AssetStats stats;
        bit exists;
    };
    struct GetAssetStats_locals
    {
        LockAssetKey key;
    };

    struct GetAssets_input
    {
        sint64 afterIndex;
    };
    struct GetAssets_output
    {
        Array<AssetView, LOCQ_PAGE> assets;
        uint64 count;
        sint64 nextIndex;
    };
    struct GetAssets_locals
    {
        sint64 idx;
        AssetView view;
    };

    struct GetSchedule_input
    {
        Asset asset;
        uint16 fromEpoch;
    };
    struct GetSchedule_output
    {
        Array<uint64, LOCQ_SCHEDULE_EPOCHS> amounts; // element i is unlocked at the end of epoch fromEpoch + i
        uint16 fromEpoch;
        uint16 lastEpoch; // last epoch with an unlock of this asset, 0 if nothing is locked
    };
    struct GetSchedule_locals
    {
        sint64 idx;
        LockData lock;
        uint64 part;
        uint32 firstEpoch;
        uint32 epoch;
        uint32 windowEnd;
        uint64 amount;
    };

    struct GetFreeShares_input
    {
        id wallet;
        Asset asset;
    };
    struct GetFreeShares_output
    {
        sint64 managed; // shares of wallet managed by LOCQ
        sint64 locked;  // part of managed bound to locks of wallet
        sint64 free;    // can be locked or released
    };
    struct GetFreeShares_locals
    {
        ParticipantKey participantKey;
        Participant participant;
    };

    struct LockQu_input
    {
        id recipient;
        uint64 amount;
        uint16 startEpoch;
        uint16 endEpoch;
    };
    struct LockQu_output
    {
        uint64 lockId;
        uint8 returnCode;
    };

    struct LockShares_input
    {
        Asset asset;
        id recipient;
        uint64 amount;
        uint16 startEpoch;
        uint16 endEpoch;
    };
    struct LockShares_output
    {
        uint64 lockId;
        uint8 returnCode;
    };

    // Common procedure of Qubic contracts (same name and layout as in QX): moves free shares out of LOCQ.
    struct TransferShareManagementRights_input
    {
        Asset asset;
        sint64 numberOfShares;
        uint32 newManagingContractIndex;
    };
    struct TransferShareManagementRights_output
    {
        sint64 transferredNumberOfShares; // 0 if refused (nothing changed, everything refunded)
    };
    struct TransferShareManagementRights_locals
    {
        ParticipantKey participantKey;
        Participant participant;
        sint64 free;
        sint64 result;
        bit contractCaller;
        ReleasedLogger logger;
    };

    // ---- private helpers ----

    struct CreateLock_input
    {
        LockData lock;
        sint64 fee;
    };
    struct CreateLock_output
    {
        uint64 lockId;
        uint8 returnCode;
    };
    struct CreateLock_locals
    {
        LockAssetKey assetKey;
        AssetStats stats;
        ParticipantKey participantKey;
        id lockerKey;
        id recipientKey;
        Participant locker;
        Participant recipient;
        bit lockerExists;
        bit recipientExists;
        bit assetExists;
        CreatedLogger logger;
    };

    struct TrackUnlock_input
    {
        LockData lock;
        uint64 part;
    };
    typedef NoData TrackUnlock_output;
    struct TrackUnlock_locals
    {
        LockAssetKey assetKey;
        AssetStats stats;
        ParticipantKey participantKey;
        id key;
        Participant participant;
        bit finished;
    };

    struct CheckLockInput_input
    {
        id recipient;
        uint64 amount;
        uint16 startEpoch;
        uint16 endEpoch;
    };
    struct CheckLockInput_output
    {
        sint64 fee;
        uint8 returnCode;
    };

    typedef NoData ClampSettings_input;
    typedef NoData ClampSettings_output;

    struct SyncDaoSetting_input
    {
        uint16 settingNumber;
    };
    typedef NoData SyncDaoSetting_output;
    struct SyncDaoSetting_locals
    {
        BITEDAO::RegisterSetting_input registerInput;
        BITEDAO::RegisterSetting_output registerOutput;
        BITEDAO::GetSetting_input getInput;
        BITEDAO::GetSetting_output getOutput;
    };

    struct LockQu_locals
    {
        CheckLockInput_input checkInput;
        CheckLockInput_output checkOutput;
        CreateLock_input createInput;
        CreateLock_output createOutput;
    };

    struct LockShares_locals
    {
        CheckLockInput_input checkInput;
        CheckLockInput_output checkOutput;
        CreateLock_input createInput;
        CreateLock_output createOutput;
        ParticipantKey participantKey;
        Participant participant;
        sint64 supply;
        sint64 managed;
    };

    // ======================== PRIVATE HELPERS ========================

    // Common checks of LockQu and LockShares. Returns the fee.
    PRIVATE_FUNCTION(CheckLockInput)
    {
        output.returnCode = LOCQ_OK;
        output.fee = 0;
        if (input.recipient == NULL_ID || input.amount == 0 || input.amount > (uint64)MAX_AMOUNT
            || input.startEpoch < qpi.epoch() || input.endEpoch < input.startEpoch || input.endEpoch > LOCQ_MAX_END_EPOCH)
        {
            output.returnCode = LOCQ_ERROR_INVALID_INPUT;
            return;
        }
        if (state.get().locks.population() >= LOCQ_MAX_LOCKS)
        {
            output.returnCode = LOCQ_ERROR_CAPACITY_FULL;
            return;
        }
        output.fee = state.get().feePerEpoch * (sint64)((uint32)input.endEpoch - (uint32)qpi.epoch() + 1);
        if (qpi.invocationReward() < output.fee)
        {
            output.returnCode = LOCQ_ERROR_INSUFFICIENT_FEE;
        }
    }

    // Stores a checked lock and updates the statistics.
    PRIVATE_PROCEDURE_WITH_LOCALS(CreateLock)
    {
        output.returnCode = LOCQ_OK;
        locals.assetKey.issuer = input.lock.issuer;
        locals.assetKey.assetName = input.lock.assetName;

        locals.participantKey.wallet = input.lock.locker;
        locals.participantKey.issuer = input.lock.issuer;
        locals.participantKey.assetName = input.lock.assetName;
        locals.participantKey.role = LOCQ_ROLE_LOCKER;
        locals.lockerKey = qpi.K12(locals.participantKey);
        locals.participantKey.wallet = input.lock.recipient;
        locals.participantKey.role = LOCQ_ROLE_RECIPIENT;
        locals.recipientKey = qpi.K12(locals.participantKey);

        locals.assetExists = state.get().assetStats.get(locals.assetKey, locals.stats);
        locals.lockerExists = state.get().participants.get(locals.lockerKey, locals.locker);
        locals.recipientExists = state.get().participants.get(locals.recipientKey, locals.recipient);

        // Capacity: the maps are sized so that this cannot fail while locks has room, checked anyway.
        if ((!locals.assetExists && state.get().assetStats.population() >= LOCQ_MAX_LOCKS)
            || (state.get().participants.population() + (locals.lockerExists ? 0 : 1) + (locals.recipientExists ? 0 : 1) > LOCQ_MAX_PARTICIPANTS))
        {
            output.returnCode = LOCQ_ERROR_CAPACITY_FULL;
            return;
        }

        state.mut().lastLockId = state.get().lastLockId + 1;
        if (state.mut().locks.set(state.get().lastLockId, input.lock) == NULL_INDEX)
        {
            output.returnCode = LOCQ_ERROR_CAPACITY_FULL;
            return;
        }
        output.lockId = state.get().lastLockId;

        if (!locals.assetExists)
        {
            setMemory(locals.stats, 0);
        }
        if (!locals.lockerExists)
        {
            setMemory(locals.locker, 0);
            locals.stats.uniqueLockers = locals.stats.uniqueLockers + 1;
        }
        if (!locals.recipientExists)
        {
            setMemory(locals.recipient, 0);
            locals.stats.uniqueRecipients = locals.stats.uniqueRecipients + 1;
        }
        locals.stats.totalLocked = locals.stats.totalLocked + input.lock.amount;
        locals.stats.lockCount = locals.stats.lockCount + 1;
        locals.locker.amount = locals.locker.amount + input.lock.amount;
        locals.locker.locks = locals.locker.locks + 1;
        locals.recipient.amount = locals.recipient.amount + input.lock.amount;
        locals.recipient.locks = locals.recipient.locks + 1;

        state.mut().assetStats.set(locals.assetKey, locals.stats);
        state.mut().participants.set(locals.lockerKey, locals.locker);
        state.mut().participants.set(locals.recipientKey, locals.recipient);
        state.mut().totalFees = state.get().totalFees + (uint64)input.fee;

        locals.logger.contractIndex = CONTRACT_INDEX;
        locals.logger.type = LOCQ_LOG_CREATED;
        locals.logger.lockId = output.lockId;
        locals.logger.lock = input.lock;
        locals.logger.fee = input.fee;
        LOG_INFO(locals.logger);
    }

    // Updates the statistics after part of a lock was unlocked. Removes entries that reach zero.
    PRIVATE_PROCEDURE_WITH_LOCALS(TrackUnlock)
    {
        locals.finished = (input.lock.remaining == input.part);
        locals.assetKey.issuer = input.lock.issuer;
        locals.assetKey.assetName = input.lock.assetName;
        state.get().assetStats.get(locals.assetKey, locals.stats);
        locals.stats.totalLocked = locals.stats.totalLocked - input.part;

        locals.participantKey.wallet = input.lock.locker;
        locals.participantKey.issuer = input.lock.issuer;
        locals.participantKey.assetName = input.lock.assetName;
        locals.participantKey.role = LOCQ_ROLE_LOCKER;
        locals.key = qpi.K12(locals.participantKey);
        state.get().participants.get(locals.key, locals.participant);
        locals.participant.amount = locals.participant.amount - input.part;
        if (locals.finished)
        {
            locals.participant.locks = locals.participant.locks - 1;
        }
        if (locals.participant.locks == 0)
        {
            state.mut().participants.removeByKey(locals.key);
            locals.stats.uniqueLockers = locals.stats.uniqueLockers - 1;
        }
        else
        {
            state.mut().participants.replace(locals.key, locals.participant);
        }

        locals.participantKey.wallet = input.lock.recipient;
        locals.participantKey.role = LOCQ_ROLE_RECIPIENT;
        locals.key = qpi.K12(locals.participantKey);
        state.get().participants.get(locals.key, locals.participant);
        locals.participant.amount = locals.participant.amount - input.part;
        if (locals.finished)
        {
            locals.participant.locks = locals.participant.locks - 1;
        }
        if (locals.participant.locks == 0)
        {
            state.mut().participants.removeByKey(locals.key);
            locals.stats.uniqueRecipients = locals.stats.uniqueRecipients - 1;
        }
        else
        {
            state.mut().participants.replace(locals.key, locals.participant);
        }

        if (locals.finished)
        {
            locals.stats.lockCount = locals.stats.lockCount - 1;
        }
        if (locals.stats.lockCount == 0)
        {
            state.mut().assetStats.removeByKey(locals.assetKey);
        }
        else
        {
            state.mut().assetStats.replace(locals.assetKey, locals.stats);
        }
    }

    // Moves the current settings into the current bounds.
    PRIVATE_PROCEDURE(ClampSettings)
    {
        if (state.get().feePerEpoch < state.get().feeLower)
        {
            state.mut().feePerEpoch = state.get().feeLower;
        }
        if (state.get().feePerEpoch > state.get().feeUpper)
        {
            state.mut().feePerEpoch = state.get().feeUpper;
        }
        if (state.get().minQu < state.get().minQuLower)
        {
            state.mut().minQu = state.get().minQuLower;
        }
        if (state.get().minQu > state.get().minQuUpper)
        {
            state.mut().minQu = state.get().minQuUpper;
        }
        if (state.get().minPermille < state.get().minPermilleLower)
        {
            state.mut().minPermille = state.get().minPermilleLower;
        }
        if (state.get().minPermille > state.get().minPermilleUpper)
        {
            state.mut().minPermille = state.get().minPermilleUpper;
        }
    }

    // Registers one setting with its bounds in BITEDAO and applies the DAO decision if it is inside the bounds.
    // If BITEDAO cannot be called, the last valid value stays.
    PRIVATE_PROCEDURE_WITH_LOCALS(SyncDaoSetting)
    {
        locals.registerInput.settingNumber = input.settingNumber;
        locals.getInput.contractIndex = SELF_INDEX;
        locals.getInput.settingNumber = input.settingNumber;
        if (input.settingNumber == LOCQ_SETTING_FEE_PER_EPOCH)
        {
            locals.registerInput.lower = state.get().feeLower;
            locals.registerInput.upper = state.get().feeUpper;
        }
        else if (input.settingNumber == LOCQ_SETTING_MIN_QU)
        {
            locals.registerInput.lower = state.get().minQuLower;
            locals.registerInput.upper = state.get().minQuUpper;
        }
        else
        {
            locals.registerInput.lower = state.get().minPermilleLower;
            locals.registerInput.upper = state.get().minPermilleUpper;
        }
        INVOKE_OTHER_CONTRACT_PROCEDURE_E(BITEDAO, RegisterSetting, locals.registerInput, locals.registerOutput, 0, registerError);

        CALL_OTHER_CONTRACT_FUNCTION_E(BITEDAO, GetSetting, locals.getInput, locals.getOutput, getSettingError);
        if (getSettingError != NoCallError || !locals.getOutput.exists
            || locals.getOutput.value < locals.registerInput.lower || locals.getOutput.value > locals.registerInput.upper)
        {
            return;
        }
        // Written only if changed: every write marks the state for a new digest.
        if (input.settingNumber == LOCQ_SETTING_FEE_PER_EPOCH)
        {
            if (state.get().feePerEpoch != locals.getOutput.value)
            {
                state.mut().feePerEpoch = locals.getOutput.value;
            }
        }
        else if (input.settingNumber == LOCQ_SETTING_MIN_QU)
        {
            if (state.get().minQu != locals.getOutput.value)
            {
                state.mut().minQu = locals.getOutput.value;
            }
        }
        else if (state.get().minPermille != locals.getOutput.value)
        {
            state.mut().minPermille = locals.getOutput.value;
        }
    }

    // ======================== FUNCTIONS ========================

    PUBLIC_FUNCTION(GetInfo)
    {
        output.feePerEpoch = state.get().feePerEpoch;
        output.minQu = state.get().minQu;
        output.minPermille = state.get().minPermille;
        output.feeLower = state.get().feeLower;
        output.feeUpper = state.get().feeUpper;
        output.minQuLower = state.get().minQuLower;
        output.minQuUpper = state.get().minQuUpper;
        output.minPermilleLower = state.get().minPermilleLower;
        output.minPermilleUpper = state.get().minPermilleUpper;
        output.lockCount = state.get().locks.population();
        output.assetCount = state.get().assetStats.population();
        output.lastLockId = state.get().lastLockId;
        output.totalLockedQu = state.get().totalLockedQu;
        output.totalFees = state.get().totalFees;
        output.totalDistributedToShareholders = state.get().totalDistributedToShareholders;
        output.totalSentToDao = state.get().totalSentToDao;
        output.totalBurned = state.get().totalBurned;
    }

    PUBLIC_FUNCTION(GetLock)
    {
        output.exists = state.get().locks.get(input.lockId, output.lock);
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetLocks)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)LOCQ_LOCK_SLOTS)
        {
            return;
        }
        for (locals.idx = state.get().locks.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().locks.nextElementIndex(locals.idx))
        {
            if (output.count >= LOCQ_PAGE)
            {
                return;
            }
            locals.view.lockId = state.get().locks.key(locals.idx);
            locals.view.lock = state.get().locks.value(locals.idx);
            output.locks.set(output.count, locals.view);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetLocksOf)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)LOCQ_LOCK_SLOTS)
        {
            return;
        }
        for (locals.idx = state.get().locks.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().locks.nextElementIndex(locals.idx))
        {
            locals.view.lock = state.get().locks.value(locals.idx);
            if (locals.view.lock.locker != input.wallet && locals.view.lock.recipient != input.wallet)
            {
                continue;
            }
            if (output.count >= LOCQ_PAGE)
            {
                return;
            }
            locals.view.lockId = state.get().locks.key(locals.idx);
            output.locks.set(output.count, locals.view);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetAssetStats)
    {
        locals.key.issuer = input.asset.issuer;
        locals.key.assetName = input.asset.assetName;
        output.exists = state.get().assetStats.get(locals.key, output.stats);
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetAssets)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)LOCQ_LOCK_SLOTS)
        {
            return;
        }
        for (locals.idx = state.get().assetStats.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().assetStats.nextElementIndex(locals.idx))
        {
            if (output.count >= LOCQ_PAGE)
            {
                return;
            }
            locals.view.asset = state.get().assetStats.key(locals.idx);
            locals.view.stats = state.get().assetStats.value(locals.idx);
            output.assets.set(output.count, locals.view);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    // Planned unlocks of an asset for 64 epochs from fromEpoch. Read the next page with fromEpoch + 64 until lastEpoch.
    PUBLIC_FUNCTION_WITH_LOCALS(GetSchedule)
    {
        output.fromEpoch = input.fromEpoch;
        output.lastEpoch = 0;
        locals.windowEnd = (uint32)input.fromEpoch + (uint32)LOCQ_SCHEDULE_EPOCHS - 1;
        for (locals.idx = state.get().locks.nextElementIndex(NULL_INDEX);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().locks.nextElementIndex(locals.idx))
        {
            locals.lock = state.get().locks.value(locals.idx);
            if (locals.lock.issuer != input.asset.issuer || locals.lock.assetName != input.asset.assetName)
            {
                continue;
            }
            // Overdue (an unlock failed and is tried again): all of the rest is due at the end of the current epoch.
            if (qpi.epoch() > locals.lock.endEpoch)
            {
                if (qpi.epoch() > output.lastEpoch)
                {
                    output.lastEpoch = qpi.epoch();
                }
                if ((uint32)qpi.epoch() >= (uint32)input.fromEpoch && (uint32)qpi.epoch() <= locals.windowEnd)
                {
                    output.amounts.set((uint32)qpi.epoch() - (uint32)input.fromEpoch,
                        output.amounts.get((uint32)qpi.epoch() - (uint32)input.fromEpoch) + locals.lock.remaining);
                }
                continue;
            }
            if (locals.lock.endEpoch > output.lastEpoch)
            {
                output.lastEpoch = locals.lock.endEpoch;
            }
            // First epoch that is not unlocked yet. The current epoch is unlocked at its end.
            locals.firstEpoch = (locals.lock.startEpoch > qpi.epoch()) ? (uint32)locals.lock.startEpoch : (uint32)qpi.epoch();
            if (locals.firstEpoch > (uint32)locals.lock.endEpoch)
            {
                locals.firstEpoch = (uint32)locals.lock.endEpoch;
            }
            locals.part = div(locals.lock.amount, (uint64)((uint32)locals.lock.endEpoch - (uint32)locals.lock.startEpoch + 1));
            locals.epoch = (locals.firstEpoch > (uint32)input.fromEpoch) ? locals.firstEpoch : (uint32)input.fromEpoch;
            for (; locals.epoch <= (uint32)locals.lock.endEpoch && locals.epoch <= locals.windowEnd; locals.epoch++)
            {
                if (locals.epoch == (uint32)locals.lock.endEpoch)
                {
                    locals.amount = locals.lock.remaining - locals.part * (uint64)((uint32)locals.lock.endEpoch - locals.firstEpoch);
                }
                else
                {
                    locals.amount = locals.part;
                }
                output.amounts.set(locals.epoch - (uint32)input.fromEpoch, output.amounts.get(locals.epoch - (uint32)input.fromEpoch) + locals.amount);
            }
        }
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetFreeShares)
    {
        // QU is not a share: its lock entries use asset name 0, which LockShares and TransferShareManagementRights reject.
        if (input.asset.assetName == 0)
        {
            return;
        }
        output.managed = qpi.numberOfShares(input.asset, { input.wallet, SELF_INDEX }, { input.wallet, SELF_INDEX });
        locals.participantKey.wallet = input.wallet;
        locals.participantKey.issuer = input.asset.issuer;
        locals.participantKey.assetName = input.asset.assetName;
        locals.participantKey.role = LOCQ_ROLE_LOCKER;
        output.locked = 0;
        if (state.get().participants.get(qpi.K12(locals.participantKey), locals.participant))
        {
            output.locked = (sint64)locals.participant.amount;
        }
        output.free = output.managed - output.locked;
        if (output.free < 0)
        {
            output.free = 0;
        }
    }

    // ======================== PROCEDURES ========================

    PUBLIC_PROCEDURE_WITH_LOCALS(LockQu)
    {
        locals.checkInput.recipient = input.recipient;
        locals.checkInput.amount = input.amount;
        locals.checkInput.startEpoch = input.startEpoch;
        locals.checkInput.endEpoch = input.endEpoch;
        CALL(CheckLockInput, locals.checkInput, locals.checkOutput);
        output.returnCode = locals.checkOutput.returnCode;
        if (output.returnCode == LOCQ_OK)
        {
            if ((sint64)input.amount > qpi.invocationReward() - locals.checkOutput.fee)
            {
                output.returnCode = LOCQ_ERROR_INSUFFICIENT_FEE;
            }
            else if ((sint64)input.amount < state.get().minQu)
            {
                output.returnCode = LOCQ_ERROR_BELOW_MINIMUM;
            }
        }
        if (output.returnCode == LOCQ_OK)
        {
            locals.createInput.lock.locker = qpi.invocator();
            locals.createInput.lock.recipient = input.recipient;
            locals.createInput.lock.issuer = NULL_ID;
            locals.createInput.lock.assetName = 0;
            locals.createInput.lock.amount = input.amount;
            locals.createInput.lock.remaining = input.amount;
            locals.createInput.lock.startEpoch = input.startEpoch;
            locals.createInput.lock.endEpoch = input.endEpoch;
            locals.createInput.fee = locals.checkOutput.fee;
            CALL(CreateLock, locals.createInput, locals.createOutput);
            output.returnCode = locals.createOutput.returnCode;
        }
        if (output.returnCode != LOCQ_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        output.lockId = locals.createOutput.lockId;
        state.mut().totalLockedQu = state.get().totalLockedQu + input.amount;
        if (qpi.invocationReward() > locals.checkOutput.fee + (sint64)input.amount)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.checkOutput.fee - (sint64)input.amount);
        }
    }

    PUBLIC_PROCEDURE_WITH_LOCALS(LockShares)
    {
        locals.checkInput.recipient = input.recipient;
        locals.checkInput.amount = input.amount;
        locals.checkInput.startEpoch = input.startEpoch;
        locals.checkInput.endEpoch = input.endEpoch;
        CALL(CheckLockInput, locals.checkInput, locals.checkOutput);
        output.returnCode = locals.checkOutput.returnCode;
        if (output.returnCode == LOCQ_OK && input.asset.assetName == 0)
        {
            output.returnCode = LOCQ_ERROR_INVALID_INPUT; // name 0 is QU, use LockQu
        }
        if (output.returnCode == LOCQ_OK && state.get().releasingForContract)
        {
            output.returnCode = LOCQ_ERROR_TRANSFER_RUNNING;
        }
        if (output.returnCode == LOCQ_OK)
        {
            // Minimum: minPermille of the current supply (burned shares are not part of it).
            locals.supply = qpi.numberOfShares(input.asset);
            if (locals.supply <= 0)
            {
                output.returnCode = LOCQ_ERROR_INVALID_INPUT;
            }
            else if ((uint128)input.amount * (uint128)1000ULL < (uint128)(uint64)locals.supply * (uint128)(uint64)state.get().minPermille)
            {
                output.returnCode = LOCQ_ERROR_BELOW_MINIMUM;
            }
        }
        if (output.returnCode == LOCQ_OK)
        {
            // Only free shares can be locked: managed by LOCQ for the caller and not bound to another lock.
            locals.managed = qpi.numberOfShares(input.asset, { qpi.invocator(), SELF_INDEX }, { qpi.invocator(), SELF_INDEX });
            locals.participantKey.wallet = qpi.invocator();
            locals.participantKey.issuer = input.asset.issuer;
            locals.participantKey.assetName = input.asset.assetName;
            locals.participantKey.role = LOCQ_ROLE_LOCKER;
            if (!state.get().participants.get(qpi.K12(locals.participantKey), locals.participant))
            {
                locals.participant.amount = 0;
            }
            if (locals.managed < 0 || (uint64)locals.managed < locals.participant.amount + input.amount)
            {
                output.returnCode = LOCQ_ERROR_NOT_ENOUGH_FREE_SHARES;
            }
        }
        if (output.returnCode == LOCQ_OK)
        {
            locals.createInput.lock.locker = qpi.invocator();
            locals.createInput.lock.recipient = input.recipient;
            locals.createInput.lock.issuer = input.asset.issuer;
            locals.createInput.lock.assetName = input.asset.assetName;
            locals.createInput.lock.amount = input.amount;
            locals.createInput.lock.remaining = input.amount;
            locals.createInput.lock.startEpoch = input.startEpoch;
            locals.createInput.lock.endEpoch = input.endEpoch;
            locals.createInput.fee = locals.checkOutput.fee;
            CALL(CreateLock, locals.createInput, locals.createOutput);
            output.returnCode = locals.createOutput.returnCode;
        }
        if (output.returnCode != LOCQ_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        output.lockId = locals.createOutput.lockId;
        if (qpi.invocationReward() > locals.checkOutput.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.checkOutput.fee);
        }
    }

    // Moves free shares of the caller (managed by LOCQ, not bound to a lock) to the contract chosen by the
    // caller, for example back to QX. The whole invocation reward is offered as the fee of that contract;
    // the rest is refunded. Locked shares never leave: on any error nothing changes and everything is refunded.
    PUBLIC_PROCEDURE_WITH_LOCALS(TransferShareManagementRights)
    {
        output.transferredNumberOfShares = 0;
        locals.result = -1;
        // Refused while a contract's release runs: a nested call from the destination's PRE_ACQUIRE_SHARES
        // would otherwise clear releasingForContract before the outer release ends.
        if (input.numberOfShares > 0 && input.asset.assetName != 0 && input.newManagingContractIndex != SELF_INDEX
            && input.newManagingContractIndex < 65536 && !state.get().releasingForContract)
        {
            locals.participantKey.wallet = qpi.invocator();
            locals.participantKey.issuer = input.asset.issuer;
            locals.participantKey.assetName = input.asset.assetName;
            locals.participantKey.role = LOCQ_ROLE_LOCKER;
            if (!state.get().participants.get(qpi.K12(locals.participantKey), locals.participant))
            {
                locals.participant.amount = 0;
            }
            locals.free = qpi.numberOfShares(input.asset, { qpi.invocator(), SELF_INDEX }, { qpi.invocator(), SELF_INDEX })
                - (sint64)locals.participant.amount;
            if (locals.free >= input.numberOfShares)
            {
                locals.contractCaller = qpi.isContractId(qpi.invocator());
                if (locals.contractCaller)
                {
                    state.mut().releasingForContract = true;
                }
                locals.result = qpi.releaseShares(input.asset, qpi.invocator(), qpi.invocator(), input.numberOfShares,
                    (uint16)input.newManagingContractIndex, (uint16)input.newManagingContractIndex, qpi.invocationReward());
                if (locals.contractCaller)
                {
                    state.mut().releasingForContract = false;
                }
            }
        }
        if (locals.result < 0)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        if (qpi.invocationReward() > locals.result)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.result);
        }
        output.transferredNumberOfShares = input.numberOfShares;
        locals.logger = ReleasedLogger{ CONTRACT_INDEX, LOCQ_LOG_RELEASED, qpi.invocator(), input.asset.issuer, input.asset.assetName, input.numberOfShares, 0 };
        LOG_INFO(locals.logger);
    }

    // ======================== SHAREHOLDER PROPOSALS ========================

    IMPLEMENT_FinalizeShareholderStateVarProposals()
    {
        // Values outside the absolute limits are ignored. A bound moved past the other bound moves that one too,
        // so two decisions of the same epoch give the same result in any order.
        // After a bound change the current value is moved into the new bounds.
        switch (input.proposal.data.variableOptions.variable)
        {
        case LOCQ_SH_VAR_FEE_LOWER:
            if (input.acceptedValue >= LOCQ_ABSOLUTE_MIN_FEE && input.acceptedValue <= LOCQ_ABSOLUTE_MAX_FEE)
            {
                if (state.get().feeLower != input.acceptedValue)
                {
                    state.mut().feeLower = input.acceptedValue;
                }
                if (state.get().feeUpper < input.acceptedValue)
                {
                    if (state.get().feeUpper != input.acceptedValue)
                    {
                        state.mut().feeUpper = input.acceptedValue;
                    }
                }
            }
            break;
        case LOCQ_SH_VAR_FEE_UPPER:
            if (input.acceptedValue >= LOCQ_ABSOLUTE_MIN_FEE && input.acceptedValue <= LOCQ_ABSOLUTE_MAX_FEE)
            {
                if (state.get().feeUpper != input.acceptedValue)
                {
                    state.mut().feeUpper = input.acceptedValue;
                }
                if (state.get().feeLower > input.acceptedValue)
                {
                    if (state.get().feeLower != input.acceptedValue)
                    {
                        state.mut().feeLower = input.acceptedValue;
                    }
                }
            }
            break;
        case LOCQ_SH_VAR_MIN_QU_LOWER:
            if (input.acceptedValue >= LOCQ_ABSOLUTE_MIN_QU && input.acceptedValue <= LOCQ_ABSOLUTE_MAX_QU)
            {
                if (state.get().minQuLower != input.acceptedValue)
                {
                    state.mut().minQuLower = input.acceptedValue;
                }
                if (state.get().minQuUpper < input.acceptedValue)
                {
                    if (state.get().minQuUpper != input.acceptedValue)
                    {
                        state.mut().minQuUpper = input.acceptedValue;
                    }
                }
            }
            break;
        case LOCQ_SH_VAR_MIN_QU_UPPER:
            if (input.acceptedValue >= LOCQ_ABSOLUTE_MIN_QU && input.acceptedValue <= LOCQ_ABSOLUTE_MAX_QU)
            {
                if (state.get().minQuUpper != input.acceptedValue)
                {
                    state.mut().minQuUpper = input.acceptedValue;
                }
                if (state.get().minQuLower > input.acceptedValue)
                {
                    if (state.get().minQuLower != input.acceptedValue)
                    {
                        state.mut().minQuLower = input.acceptedValue;
                    }
                }
            }
            break;
        case LOCQ_SH_VAR_MIN_PERMILLE_LOWER:
            if (input.acceptedValue >= LOCQ_ABSOLUTE_MIN_PERMILLE && input.acceptedValue <= LOCQ_ABSOLUTE_MAX_PERMILLE)
            {
                if (state.get().minPermilleLower != input.acceptedValue)
                {
                    state.mut().minPermilleLower = input.acceptedValue;
                }
                if (state.get().minPermilleUpper < input.acceptedValue)
                {
                    if (state.get().minPermilleUpper != input.acceptedValue)
                    {
                        state.mut().minPermilleUpper = input.acceptedValue;
                    }
                }
            }
            break;
        case LOCQ_SH_VAR_MIN_PERMILLE_UPPER:
            if (input.acceptedValue >= LOCQ_ABSOLUTE_MIN_PERMILLE && input.acceptedValue <= LOCQ_ABSOLUTE_MAX_PERMILLE)
            {
                if (state.get().minPermilleUpper != input.acceptedValue)
                {
                    state.mut().minPermilleUpper = input.acceptedValue;
                }
                if (state.get().minPermilleLower > input.acceptedValue)
                {
                    if (state.get().minPermilleLower != input.acceptedValue)
                    {
                        state.mut().minPermilleLower = input.acceptedValue;
                    }
                }
            }
            break;
        }
        CALL(ClampSettings, output, output); // both NoData
    }

    IMPLEMENT_DEFAULT_SHAREHOLDER_PROPOSAL_VOTING(LOCQ_SH_VAR_COUNT, LOCQ_SHAREHOLDER_PROPOSAL_FEE)

    // ======================== REGISTRATION ========================

    REGISTER_USER_FUNCTIONS_AND_PROCEDURES()
    {
        REGISTER_USER_FUNCTION(GetInfo, 1);
        REGISTER_USER_FUNCTION(GetLock, 2);
        REGISTER_USER_FUNCTION(GetLocks, 3);
        REGISTER_USER_FUNCTION(GetLocksOf, 4);
        REGISTER_USER_FUNCTION(GetAssetStats, 5);
        REGISTER_USER_FUNCTION(GetAssets, 6);
        REGISTER_USER_FUNCTION(GetSchedule, 7);
        REGISTER_USER_FUNCTION(GetFreeShares, 8);

        REGISTER_USER_PROCEDURE(LockQu, 1);
        REGISTER_USER_PROCEDURE(LockShares, 2);
        REGISTER_USER_PROCEDURE(TransferShareManagementRights, 3);

        REGISTER_SHAREHOLDER_PROPOSAL_VOTING();
    }

    // ======================== SYSTEM PROCEDURES ========================

    INITIALIZE()
    {
        state.mut().feePerEpoch = LOCQ_DEFAULT_FEE_PER_EPOCH;
        state.mut().feeLower = LOCQ_DEFAULT_FEE_LOWER;
        state.mut().feeUpper = LOCQ_DEFAULT_FEE_UPPER;
        state.mut().minQu = LOCQ_DEFAULT_MIN_QU;
        state.mut().minQuLower = LOCQ_DEFAULT_MIN_QU_LOWER;
        state.mut().minQuUpper = LOCQ_DEFAULT_MIN_QU_UPPER;
        state.mut().minPermille = LOCQ_DEFAULT_MIN_PERMILLE;
        state.mut().minPermilleLower = LOCQ_DEFAULT_MIN_PERMILLE_LOWER;
        state.mut().minPermilleUpper = LOCQ_DEFAULT_MIN_PERMILLE_UPPER;
    }

    struct BEGIN_EPOCH_locals
    {
        SyncDaoSetting_input syncInput;
        SyncDaoSetting_output syncOutput;
    };

    BEGIN_EPOCH_WITH_LOCALS()
    {
        for (locals.syncInput.settingNumber = 0; locals.syncInput.settingNumber < LOCQ_SETTING_COUNT; locals.syncInput.settingNumber++)
        {
            CALL(SyncDaoSetting, locals.syncInput, locals.syncOutput);
        }
    }

    struct END_EPOCH_locals
    {
        sint64 idx;
        uint64 lockId;
        LockData lock;
        uint64 part;
        sint64 transferResult;
        bit unlocked;
        TrackUnlock_input trackInput;
        TrackUnlock_output trackOutput;

        Entity entity;
        sint64 balance;
        uint64 revenue;
        uint64 toShareholders;
        uint64 toDao;
        DistributionLogger distributionLogger;
        uint64 shareholderPart;
        uint64 daoPart;
        uint64 perShare;
        Logger logger;
    };

    END_EPOCH_WITH_LOCALS()
    {
        // ---- Shareholder proposals (bounds) ----
        CALL(FinalizeShareholderStateVarProposals, input, output);

        // ---- Unlocks ----
        for (locals.idx = state.get().locks.nextElementIndex(NULL_INDEX);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().locks.nextElementIndex(locals.idx))
        {
            locals.lock = state.get().locks.value(locals.idx);
            if (qpi.epoch() < locals.lock.startEpoch)
            {
                continue;
            }
            locals.lockId = state.get().locks.key(locals.idx);
            if (qpi.epoch() >= locals.lock.endEpoch)
            {
                locals.part = locals.lock.remaining;
            }
            else
            {
                locals.part = div(locals.lock.amount, (uint64)((uint32)locals.lock.endEpoch - (uint32)locals.lock.startEpoch + 1));
                if (locals.part > locals.lock.remaining)
                {
                    locals.part = locals.lock.remaining;
                }
            }
            if (locals.part == 0)
            {
                continue;
            }

            locals.unlocked = true;
            if (locals.lock.assetName == 0)
            {
                // A contract recipient can refuse QU (not constructed yet, in error, destroyed).
                // Then the part stays locked (not revenue) and is tried again at the end of the next epoch.
                if (qpi.transfer(locals.lock.recipient, (sint64)locals.part) < 0)
                {
                    locals.unlocked = false;
                    locals.logger = Logger{ CONTRACT_INDEX, LOCQ_LOG_UNLOCK_FAILED, locals.lock.recipient, locals.lockId, (sint64)locals.part, 0, 0 };
                    LOG_INFO(locals.logger);
                }
                else
                {
                    state.mut().totalLockedQu = state.get().totalLockedQu - locals.part;
                }
            }
            else if (locals.lock.recipient != locals.lock.locker)
            {
                // Shares move from the locker to the recipient and stay managed by LOCQ.
                locals.transferResult = qpi.transferShareOwnershipAndPossession(locals.lock.assetName, locals.lock.issuer,
                    locals.lock.locker, locals.lock.locker, (sint64)locals.part, locals.lock.recipient);
                if (locals.transferResult < 0)
                {
                    // Should never happen. The part is tried again at the end of the next epoch.
                    locals.unlocked = false;
                    locals.logger = Logger{ CONTRACT_INDEX, LOCQ_LOG_UNLOCK_FAILED, locals.lock.recipient, locals.lockId, (sint64)locals.part, 0, 0 };
                    LOG_INFO(locals.logger);
                }
            }
            if (!locals.unlocked)
            {
                continue;
            }

            locals.trackInput.lock = locals.lock;
            locals.trackInput.part = locals.part;
            CALL(TrackUnlock, locals.trackInput, locals.trackOutput);

            locals.lock.remaining = locals.lock.remaining - locals.part;
            if (locals.lock.remaining == 0)
            {
                state.mut().locks.removeByIndex(locals.idx);
                locals.logger = Logger{ CONTRACT_INDEX, LOCQ_LOG_FINISHED, locals.lock.recipient, locals.lockId, (sint64)locals.part, 0, 0 };
            }
            else
            {
                state.mut().locks.replace(locals.lockId, locals.lock);
                locals.logger = Logger{ CONTRACT_INDEX, LOCQ_LOG_UNLOCKED, locals.lock.recipient, locals.lockId, (sint64)locals.part, locals.lock.remaining, 0 };
            }
            LOG_INFO(locals.logger);
        }

        // ---- Revenue: QU balance that is not locked ----
        qpi.getEntity(SELF, locals.entity);
        locals.balance = locals.entity.incomingAmount - locals.entity.outgoingAmount - (sint64)state.get().totalLockedQu;
        if (locals.balance > 0)
        {
            locals.revenue = (uint64)locals.balance;
            locals.toShareholders = 0;
            locals.toDao = 0;
            locals.shareholderPart = div((uint128)(uint64)locals.balance * (uint128)LOCQ_SHAREHOLDER_PERCENT, (uint128)100ULL).low;
            locals.daoPart = div((uint128)(uint64)locals.balance * (uint128)LOCQ_DAO_PERCENT, (uint128)100ULL).low;

            locals.perShare = div(locals.shareholderPart, (uint64)NUMBER_OF_COMPUTORS);
            if (locals.perShare > 0)
            {
                if (qpi.distributeDividends((sint64)locals.perShare))
                {
                    // Only what left the contract counts: the dividend of shares owned by LOCQ itself comes back
                    // to the balance and is burned below.
                    qpi.getEntity(SELF, locals.entity);
                    locals.toShareholders = locals.revenue
                        - (uint64)(locals.entity.incomingAmount - locals.entity.outgoingAmount - (sint64)state.get().totalLockedQu);
                    state.mut().totalDistributedToShareholders = state.get().totalDistributedToShareholders + locals.toShareholders;
                }
            }

            if (locals.daoPart > 0)
            {
                if (qpi.transfer(id(BITEDAO_CONTRACT_INDEX, 0, 0, 0), (sint64)locals.daoPart) >= 0)
                {
                    locals.toDao = locals.daoPart;
                    state.mut().totalSentToDao = state.get().totalSentToDao + locals.daoPart;
                }
            }

            // Burn share and remainders (fills the execution fee reserve).
            qpi.getEntity(SELF, locals.entity);
            locals.balance = locals.entity.incomingAmount - locals.entity.outgoingAmount - (sint64)state.get().totalLockedQu;
            if (locals.balance > 0)
            {
                qpi.burn(locals.balance);
                state.mut().totalBurned = state.get().totalBurned + (uint64)locals.balance;
            }
            else
            {
                locals.balance = 0;
            }

            locals.distributionLogger = DistributionLogger{ CONTRACT_INDEX, LOCQ_LOG_DISTRIBUTION, locals.revenue, locals.toShareholders,
                locals.toDao, (uint64)locals.balance, 0 };
            LOG_INFO(locals.distributionLogger);
        }

        // Writing to the state marks it for a new digest, so the maps are touched only if they need cleanup.
        if (state.get().locks.needsCleanup())
        {
            state.mut().locks.cleanup();
        }
        if (state.get().assetStats.needsCleanup())
        {
            state.mut().assetStats.cleanup();
        }
        if (state.get().participants.needsCleanup())
        {
            state.mut().participants.cleanup();
        }
    }

    // ======================== SHARE CALLBACKS ========================

    // Accepts management rights of any shares the owner also possesses (like MsVault). They become free shares of the owner.
    PRE_ACQUIRE_SHARES()
    {
        output.requestedFee = 0;
        output.allowTransfer = (input.owner == input.possessor && input.numberOfShares > 0);
    }
};
