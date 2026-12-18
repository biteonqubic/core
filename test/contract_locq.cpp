#define NO_UEFI

#include "contract_testing.h"
#include "test_util.h"

namespace
{
class LocqLoggingEnv : public ::testing::Environment
{
public:
    void SetUp() override { __pauseLogMessage(); }
};
::testing::Environment* const locqLoggingEnv = ::testing::AddGlobalTestEnvironment(new LocqLoggingEnv);
}

static const id LOCQ_SELF = id(LOCQ_CONTRACT_INDEX, 0, 0, 0);
static const id DAO_SELF = id(BITEDAO_CONTRACT_INDEX, 0, 0, 0);
static const sint64 FEE = 10000000LL;
static const uint64 MIN_QU = 10000000000ULL;
static const sint64 TOKEN_SUPPLY = 1000000;

static id lockUser(uint64 i)
{
    return id(i + 500, i * 11 + 5, i + 77, i * 17 + 9);
}

static Asset quAsset()
{
    return Asset{ NULL_ID, 0 };
}

class ContractTestingLocq : protected ContractTesting
{
public:
    id tokenIssuer;
    Asset token;

    ContractTestingLocq()
    {
        initEmptySpectrum();
        initEmptyUniverse();
        system.epoch = contractDescriptions[LOCQ_CONTRACT_INDEX].constructionEpoch;

        INIT_CONTRACT(QX);
        callSystemProcedure(QX_CONTRACT_INDEX, INITIALIZE);
        INIT_CONTRACT(BITEDAO);
        callSystemProcedure(BITEDAO_CONTRACT_INDEX, INITIALIZE);
        INIT_CONTRACT(LOCQ);
        callSystemProcedure(LOCQ_CONTRACT_INDEX, INITIALIZE);
        callSystemProcedure(LOCQ_CONTRACT_INDEX, BEGIN_EPOCH);

        tokenIssuer = lockUser(1000);
        token = Asset{ tokenIssuer, assetNameFromString("TOKA") };
        increaseEnergy(tokenIssuer, 2000000000LL);
        EXPECT_EQ(issueQxAsset(tokenIssuer, token.assetName, TOKEN_SUPPLY), TOKEN_SUPPLY);
    }

    LOCQ::StateData* lockState() { return (LOCQ::StateData*)contractStates[LOCQ_CONTRACT_INDEX]; }
    void setQxTransferFee(uint32 fee) { ((QX::StateData*)contractStates[QX_CONTRACT_INDEX])->_transferFee = fee; }
    BITEDAO::StateData* daoState() { return (BITEDAO::StateData*)contractStates[BITEDAO_CONTRACT_INDEX]; }

    // END_EPOCH runs from the highest contract index down, BEGIN_EPOCH from the lowest up.
    void endEpoch()
    {
        callSystemProcedure(LOCQ_CONTRACT_INDEX, END_EPOCH);
        callSystemProcedure(BITEDAO_CONTRACT_INDEX, END_EPOCH);
        system.epoch++;
        callSystemProcedure(LOCQ_CONTRACT_INDEX, BEGIN_EPOCH);
    }

    uint16 epoch() const { return system.epoch; }

    void endEpochLockOnly() { callSystemProcedure(LOCQ_CONTRACT_INDEX, END_EPOCH); }

    BITEDAO::GetRegisteredSettings_output daoRegistered()
    {
        BITEDAO::GetRegisteredSettings_input input{ NULL_INDEX };
        BITEDAO::GetRegisteredSettings_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 5, input, output);
        return output;
    }

    // Issues BITE and stakes amount for member in BITEDAO.
    void stakeInDao(const id& member, sint64 amount)
    {
        const id biteIssuer = daoState()->bite.issuer;
        increaseEnergy(biteIssuer, 2000000000LL);
        EXPECT_EQ(issueQxAsset(biteIssuer, BITEDAO_BITE_ASSET_NAME, 10000000000LL), 10000000000LL);
        const Asset bite{ biteIssuer, BITEDAO_BITE_ASSET_NAME };
        EXPECT_EQ(qxTransfer(bite, biteIssuer, amount, member), amount);
        QX::TransferShareManagementRights_input in;
        QX::TransferShareManagementRights_output out;
        in.asset = bite;
        in.newManagingContractIndex = BITEDAO_CONTRACT_INDEX;
        in.numberOfShares = amount;
        increaseEnergy(member, 1);
        invokeUserProcedure(QX_CONTRACT_INDEX, 9, in, out, member, 0);
        EXPECT_EQ(out.transferredNumberOfShares, amount);
    }

    BITEDAO::SubmitProposal_output daoPropose(const id& member, uint16 setting, sint64 value)
    {
        BITEDAO::SubmitProposal_input in;
        setMemory(in, 0);
        in.value = value;
        in.targetContract = LOCQ_CONTRACT_INDEX;
        in.settingNumber = setting;
        BITEDAO::SubmitProposal_output out;
        increaseEnergy(member, 10000000);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 2, in, out, member, 10000000);
        return out;
    }

    uint8 daoVote(const id& member, uint64 slot, uint64 proposalId)
    {
        BITEDAO::Vote_input in{ slot, proposalId, BITEDAO_VOTE_YES };
        BITEDAO::Vote_output out;
        increaseEnergy(member, 10000);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 3, in, out, member, 10000);
        return out.returnCode;
    }

    sint64 issueQxAsset(const id& who, uint64 assetName, sint64 numberOfShares)
    {
        QX::IssueAsset_input input{ assetName, numberOfShares, 0, 0 };
        QX::IssueAsset_output output;
        invokeUserProcedure(QX_CONTRACT_INDEX, 1, input, output, who, 1000000000LL);
        return output.issuedNumberOfShares;
    }

    sint64 qxTransfer(const Asset& asset, const id& from, sint64 numberOfShares, const id& to)
    {
        QX::TransferShareOwnershipAndPossession_input input;
        QX::TransferShareOwnershipAndPossession_output output;
        input.assetName = asset.assetName;
        input.issuer = asset.issuer;
        input.newOwnerAndPossessor = to;
        input.numberOfShares = numberOfShares;
        increaseEnergy(from, 100);
        invokeUserProcedure(QX_CONTRACT_INDEX, 2, input, output, from, 100);
        return output.transferredNumberOfShares;
    }

    // Step 1 of a share lock: management rights from QX to LOCQ.
    sint64 toLock(const Asset& asset, const id& who, sint64 numberOfShares)
    {
        QX::TransferShareManagementRights_input input;
        QX::TransferShareManagementRights_output output;
        input.asset = asset;
        input.newManagingContractIndex = LOCQ_CONTRACT_INDEX;
        input.numberOfShares = numberOfShares;
        increaseEnergy(who, 1);
        invokeUserProcedure(QX_CONTRACT_INDEX, 9, input, output, who, 0);
        return output.transferredNumberOfShares;
    }

    void giveAndManage(const id& who, sint64 numberOfShares)
    {
        EXPECT_EQ(qxTransfer(token, tokenIssuer, numberOfShares, who), numberOfShares);
        EXPECT_EQ(toLock(token, who, numberOfShares), numberOfShares);
    }

    sint64 sharesUnder(const Asset& asset, const id& who, uint16 managingContract)
    {
        return numberOfPossessedShares(asset.assetName, asset.issuer, who, who, managingContract, managingContract);
    }

    LOCQ::LockQu_output lockQu(const id& who, const id& recipient, uint64 amount, uint16 start, uint16 end, sint64 reward)
    {
        LOCQ::LockQu_input input{ recipient, amount, start, end };
        LOCQ::LockQu_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(LOCQ_CONTRACT_INDEX, 1, input, output, who, reward);
        return output;
    }

    // Reward is the exact fee unless given.
    LOCQ::LockQu_output lockQuPaid(const id& who, const id& recipient, uint64 amount, uint16 start, uint16 end)
    {
        return lockQu(who, recipient, amount, start, end, (sint64)amount + FEE * (end - epoch() + 1));
    }

    LOCQ::LockShares_output lockShares(const Asset& asset, const id& who, const id& recipient, uint64 amount, uint16 start, uint16 end, sint64 reward = -1)
    {
        if (reward < 0)
            reward = FEE * (end - epoch() + 1);
        LOCQ::LockShares_input input;
        input.asset = asset;
        input.recipient = recipient;
        input.amount = amount;
        input.startEpoch = start;
        input.endEpoch = end;
        LOCQ::LockShares_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(LOCQ_CONTRACT_INDEX, 2, input, output, who, reward);
        return output;
    }

    // Free shares leave LOCQ with the common TransferShareManagementRights procedure (QX fee 100).
    // Returns the shares moved (0 = refused, nothing changed).
    sint64 release(const Asset& asset, const id& who, sint64 numberOfShares, sint64 reward = 100, uint32 toContract = QX_CONTRACT_INDEX)
    {
        LOCQ::TransferShareManagementRights_input input{ asset, numberOfShares, toContract };
        LOCQ::TransferShareManagementRights_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(LOCQ_CONTRACT_INDEX, 3, input, output, who, reward);
        return output.transferredNumberOfShares;
    }

    LOCQ::GetInfo_output info()
    {
        LOCQ::GetInfo_input input;
        LOCQ::GetInfo_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 1, input, output);
        return output;
    }

    LOCQ::GetLock_output getLock(uint64 lockId)
    {
        LOCQ::GetLock_input input{ lockId };
        LOCQ::GetLock_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 2, input, output);
        return output;
    }

    LOCQ::GetLocks_output getLocks(sint64 afterIndex = NULL_INDEX)
    {
        LOCQ::GetLocks_input input{ afterIndex };
        LOCQ::GetLocks_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 3, input, output);
        return output;
    }

    LOCQ::GetLocksOf_output getLocksOf(const id& wallet, sint64 afterIndex = NULL_INDEX)
    {
        LOCQ::GetLocksOf_input input{ wallet, afterIndex };
        LOCQ::GetLocksOf_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 4, input, output);
        return output;
    }

    LOCQ::GetAssetStats_output stats(const Asset& asset)
    {
        LOCQ::GetAssetStats_input input{ asset };
        LOCQ::GetAssetStats_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 5, input, output);
        return output;
    }

    LOCQ::GetAssets_output assets(sint64 afterIndex = NULL_INDEX)
    {
        LOCQ::GetAssets_input input{ afterIndex };
        LOCQ::GetAssets_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 6, input, output);
        return output;
    }

    LOCQ::GetSchedule_output schedule(const Asset& asset, uint16 fromEpoch)
    {
        LOCQ::GetSchedule_input input;
        input.asset = asset;
        input.fromEpoch = fromEpoch;
        LOCQ::GetSchedule_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 7, input, output);
        return output;
    }

    LOCQ::GetFreeShares_output freeShares(const id& wallet, const Asset& asset)
    {
        LOCQ::GetFreeShares_input input{ wallet, asset };
        LOCQ::GetFreeShares_output output;
        callFunction(LOCQ_CONTRACT_INDEX, 8, input, output);
        return output;
    }

    // Sum of all statistics must match the locks.
    void checkConsistency()
    {
        uint64 lockedQu = 0;
        uint64 count = 0;
        for (sint64 i = lockState()->locks.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = lockState()->locks.nextElementIndex(i))
        {
            const LOCQ::LockData& l = lockState()->locks.value(i);
            EXPECT_GT(l.remaining, 0ULL);
            EXPECT_LE(l.remaining, l.amount);
            if (l.assetName == 0)
                lockedQu += l.remaining;
            count++;
        }
        EXPECT_EQ(lockedQu, lockState()->totalLockedQu);
        uint64 statLocks = 0;
        for (sint64 i = lockState()->assetStats.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = lockState()->assetStats.nextElementIndex(i))
        {
            statLocks += lockState()->assetStats.value(i).lockCount;
        }
        EXPECT_EQ(statLocks, count);
        EXPECT_GE(getBalance(LOCQ_SELF), (sint64)lockState()->totalLockedQu);
    }
};

// ---------------------------------------------------------------- QU locks

TEST(ContractLocq, QuLockUnlocksInOneEpoch)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();

    LOCQ::LockQu_output out = t.lockQu(a, b, MIN_QU, e, e, (sint64)MIN_QU + FEE + 7);
    EXPECT_EQ(out.returnCode, LOCQ_OK);
    EXPECT_EQ(out.lockId, 1ULL);
    EXPECT_EQ(getBalance(a), 7); // excess refunded
    EXPECT_EQ(getBalance(LOCQ_SELF), (sint64)MIN_QU + FEE);

    LOCQ::GetAssetStats_output s = t.stats(quAsset());
    EXPECT_TRUE(s.exists);
    EXPECT_EQ(s.stats.totalLocked, MIN_QU);
    EXPECT_EQ(s.stats.lockCount, 1ULL);
    EXPECT_EQ(s.stats.uniqueLockers, 1ULL);
    EXPECT_EQ(s.stats.uniqueRecipients, 1ULL);
    EXPECT_EQ(t.info().totalLockedQu, MIN_QU);
    t.checkConsistency();

    // LOCQ runs END_EPOCH before BITEDAO: the DAO part arrives before the DAO distributes.
    t.endEpochLockOnly();
    EXPECT_EQ(getBalance(b), (sint64)MIN_QU);
    EXPECT_EQ(getBalance(DAO_SELF), FEE / 4);
    EXPECT_EQ(getBalance(LOCQ_SELF), 0);
    EXPECT_FALSE(t.getLock(1).exists);
    EXPECT_FALSE(t.stats(quAsset()).exists);
    EXPECT_EQ(t.info().totalLockedQu, 0ULL);
    EXPECT_EQ(t.info().totalSentToDao, (uint64)(FEE / 4));
    t.checkConsistency();
}

// A contract recipient that cannot take QU yet (here QID before its construction epoch):
// the part stays locked, is not revenue, and is delivered once the contract can take it.
// A share lock may have a contract address as recipient: the shares go to that contract (managed by LOCQ)
// and other locks unlock as usual.
TEST(ContractLocq, SharesToContractRecipient)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const id contract(QX_CONTRACT_INDEX, 0, 0, 0);
    const uint16 e = t.epoch();
    t.giveAndManage(a, 200000);

    EXPECT_EQ(t.lockShares(t.token, a, contract, 60000, e, e).returnCode, LOCQ_OK);
    EXPECT_EQ(t.lockShares(t.token, a, b, 70000, e, e).returnCode, LOCQ_OK);
    EXPECT_EQ(t.freeShares(a, t.token).free, 70000);

    t.endEpoch();
    EXPECT_EQ(t.sharesUnder(t.token, contract, LOCQ_CONTRACT_INDEX), 60000);
    EXPECT_EQ(t.sharesUnder(t.token, b, LOCQ_CONTRACT_INDEX), 70000);
    EXPECT_EQ(t.sharesUnder(t.token, a, LOCQ_CONTRACT_INDEX), 70000);
    EXPECT_EQ(t.freeShares(a, t.token).free, 70000);
    EXPECT_FALSE(t.stats(t.token).exists);
    t.checkConsistency();
}

// A contract moving its free shares out of LOCQ: while qpi.releaseShares runs (and the destination's
// PRE_ACQUIRE_SHARES could call back into LOCQ), LockShares is refused; afterwards everything works as usual.
// Wallet exits never set the flag.
TEST(ContractLocq, NoLockWhileContractSharesLeave)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const id contract(QX_CONTRACT_INDEX, 0, 0, 0);
    const uint16 e = t.epoch();
    t.giveAndManage(a, 200000);
    EXPECT_EQ(t.lockShares(t.token, a, contract, 60000, e, e).returnCode, LOCQ_OK);
    t.endEpoch();
    EXPECT_EQ(t.sharesUnder(t.token, contract, LOCQ_CONTRACT_INDEX), 60000);

    // While the flag is set, LockShares is refused and refunded
    t.lockState()->releasingForContract = true;
    sint64 before = getBalance(a);
    EXPECT_EQ(t.lockShares(t.token, a, b, 60000, t.epoch(), t.epoch()).returnCode, LOCQ_ERROR_TRANSFER_RUNNING);
    EXPECT_EQ(getBalance(a), before + FEE); // the helper added the fee, all refunded
    // A nested exit (as from the destination's PRE_ACQUIRE_SHARES) is refused and cannot clear the flag
    EXPECT_EQ(t.release(t.token, contract, 1, 100, QX_CONTRACT_INDEX), 0);
    EXPECT_TRUE(t.lockState()->releasingForContract);
    EXPECT_EQ(t.release(t.token, a, 1), 0);
    EXPECT_TRUE(t.lockState()->releasingForContract);
    t.lockState()->releasingForContract = false;

    // The contract moves its shares out: the flag is cleared again
    EXPECT_EQ(t.release(t.token, contract, 60000, 100, QX_CONTRACT_INDEX), (sint64)(60000));
    EXPECT_FALSE(t.lockState()->releasingForContract);
    EXPECT_EQ(t.sharesUnder(t.token, contract, QX_CONTRACT_INDEX), 60000);
    EXPECT_EQ(t.sharesUnder(t.token, contract, LOCQ_CONTRACT_INDEX), 0);

    // A wallet exit leaves the flag untouched, and locking works again
    EXPECT_EQ(t.release(t.token, a, 10000), (sint64)(10000));
    EXPECT_FALSE(t.lockState()->releasingForContract);
    EXPECT_EQ(t.lockShares(t.token, a, b, 60000, t.epoch(), t.epoch()).returnCode, LOCQ_OK);
    t.checkConsistency();
}

TEST(ContractLocq, QuToContractThatCannotReceiveStaysLocked)
{
    ContractTestingLocq t;
    const id a = lockUser(1);
    const id contract(QID_CONTRACT_INDEX, 0, 0, 0);
    const uint16 e = t.epoch();
    ASSERT_LT(e, contractDescriptions[QID_CONTRACT_INDEX].constructionEpoch);

    EXPECT_EQ(t.lockQuPaid(a, contract, MIN_QU, e, e).returnCode, LOCQ_OK);
    while (t.epoch() < contractDescriptions[QID_CONTRACT_INDEX].constructionEpoch)
    {
        t.endEpochLockOnly();
        system.epoch++;
        EXPECT_EQ(getBalance(contract), 0);
        EXPECT_TRUE(t.getLock(1).exists);
        EXPECT_EQ(t.getLock(1).lock.remaining, MIN_QU);
        EXPECT_EQ(t.info().totalLockedQu, MIN_QU);
        EXPECT_EQ(getBalance(LOCQ_SELF), (sint64)MIN_QU); // only the fee was revenue
        t.checkConsistency();

        // The overdue part shows up in the schedule at the current epoch
        LOCQ::GetSchedule_output sch = t.schedule(quAsset(), t.epoch());
        EXPECT_EQ(sch.lastEpoch, t.epoch());
        EXPECT_EQ(sch.amounts.get(0), MIN_QU);
        EXPECT_EQ(sch.amounts.get(1), 0ULL);
    }

    t.endEpochLockOnly(); // the contract exists now
    EXPECT_EQ(getBalance(contract), (sint64)MIN_QU);
    EXPECT_FALSE(t.getLock(1).exists);
    EXPECT_EQ(t.info().totalLockedQu, 0ULL);
    EXPECT_EQ(getBalance(LOCQ_SELF), 0);
    t.checkConsistency();
}

// Installments a contract recipient misses while it cannot take QU are paid with the last installment.
TEST(ContractLocq, MissedInstallmentsArePaidLater)
{
    ContractTestingLocq t;
    const id a = lockUser(1);
    const id contract(QID_CONTRACT_INDEX, 0, 0, 0);
    const uint16 e = t.epoch();
    ASSERT_EQ(contractDescriptions[QID_CONTRACT_INDEX].constructionEpoch, e + 2);

    // 4 installments of 2.5B in epochs e .. e+3; the contract exists from e+2 on
    EXPECT_EQ(t.lockQuPaid(a, contract, MIN_QU, e, e + 3).returnCode, LOCQ_OK);
    for (int i = 0; i < 2; i++)
    {
        t.endEpochLockOnly();
        system.epoch++;
    }
    EXPECT_EQ(getBalance(contract), 0);
    EXPECT_EQ(t.getLock(1).lock.remaining, MIN_QU);

    // Schedule from now: one installment this epoch, the rest at the end
    LOCQ::GetSchedule_output sch = t.schedule(quAsset(), t.epoch());
    EXPECT_EQ(sch.lastEpoch, e + 3);
    EXPECT_EQ(sch.amounts.get(0), 2500000000ULL);
    EXPECT_EQ(sch.amounts.get(1), 7500000000ULL);

    t.endEpochLockOnly();
    system.epoch++;
    EXPECT_EQ(getBalance(contract), 2500000000LL);
    t.endEpochLockOnly();
    system.epoch++;
    EXPECT_EQ(getBalance(contract), (sint64)MIN_QU);
    EXPECT_FALSE(t.getLock(1).exists);
    EXPECT_EQ(t.info().totalLockedQu, 0ULL);
    t.checkConsistency();
}

TEST(ContractLocq, QuLockInstallmentsWithRemainderAtTheEnd)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    const uint64 amount = MIN_QU + 3;

    // Starts next epoch, 4 parts, fee for 5 epochs
    LOCQ::LockQu_output out = t.lockQu(a, b, amount, e + 1, e + 4, (sint64)amount + 5 * FEE);
    EXPECT_EQ(out.returnCode, LOCQ_OK);

    LOCQ::GetSchedule_output sch = t.schedule(quAsset(), e);
    EXPECT_EQ(sch.lastEpoch, e + 4);
    EXPECT_EQ(sch.amounts.get(0), 0ULL);
    EXPECT_EQ(sch.amounts.get(1), 2500000000ULL);
    EXPECT_EQ(sch.amounts.get(2), 2500000000ULL);
    EXPECT_EQ(sch.amounts.get(3), 2500000000ULL);
    EXPECT_EQ(sch.amounts.get(4), 2500000003ULL);
    EXPECT_EQ(sch.amounts.get(5), 0ULL);

    t.endEpoch();
    EXPECT_EQ(getBalance(b), 0);
    t.endEpoch();
    EXPECT_EQ(getBalance(b), 2500000000LL);
    EXPECT_EQ(t.getLock(out.lockId).lock.remaining, 7500000003ULL);

    // Schedule after some unlocks still adds up to the remaining amount
    sch = t.schedule(quAsset(), t.epoch());
    EXPECT_EQ(sch.amounts.get(0) + sch.amounts.get(1) + sch.amounts.get(2), 7500000003ULL);
    t.checkConsistency();

    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(getBalance(b), 7500000000LL);
    t.endEpoch();
    EXPECT_EQ(getBalance(b), (sint64)amount);
    EXPECT_FALSE(t.getLock(out.lockId).exists);
    EXPECT_EQ(getBalance(LOCQ_SELF), 0);
    t.checkConsistency();
}

TEST(ContractLocq, InvalidLocksAreRefunded)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();

    EXPECT_EQ(t.lockQuPaid(a, NULL_ID, MIN_QU, e, e).returnCode, LOCQ_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.lockQuPaid(a, b, 0, e, e).returnCode, LOCQ_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.lockQu(a, b, MIN_QU, e - 1, e, (sint64)MIN_QU + 2 * FEE).returnCode, LOCQ_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU, e + 2, e + 1).returnCode, LOCQ_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU - 1, e, e).returnCode, LOCQ_ERROR_BELOW_MINIMUM);
    // The end epoch must leave room for schedule paging in the uint16 epoch range
    EXPECT_EQ(t.lockQu(a, b, MIN_QU, e, LOCQ_MAX_END_EPOCH + 1, (sint64)MIN_QU + FEE * (LOCQ_MAX_END_EPOCH + 2 - e)).returnCode, LOCQ_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.lockQu(a, b, MIN_QU, e, e + 1, FEE).returnCode, LOCQ_ERROR_INSUFFICIENT_FEE);        // fee for 2 epochs missing
    EXPECT_EQ(t.lockQu(a, b, MIN_QU, e, e, (sint64)MIN_QU + FEE - 1).returnCode, LOCQ_ERROR_INSUFFICIENT_FEE); // amount + fee missing 1
    EXPECT_EQ(t.lockShares(quAsset(), a, b, 1, e, e).returnCode, LOCQ_ERROR_INVALID_INPUT);             // QU through LockShares

    EXPECT_EQ(getBalance(LOCQ_SELF), 0);
    EXPECT_EQ(t.info().lockCount, 0ULL);
    EXPECT_EQ(t.info().lastLockId, 0ULL);
}

TEST(ContractLocq, QuSentDirectlyIsRevenueAndLockedQuIsUntouched)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU, e + 5, e + 5).returnCode, LOCQ_OK);
    increaseEnergy(LOCQ_SELF, 4000000);

    t.endEpoch();
    // 6 epochs fee + 4M direct: all distributed, the locked QU stays
    EXPECT_EQ(getBalance(LOCQ_SELF), (sint64)MIN_QU);
    EXPECT_EQ(t.info().totalLockedQu, MIN_QU);
    t.checkConsistency();
}

// QU is not a share: GetFreeShares answers 0 for it even when the wallet has QU locks.
TEST(ContractLocq, FreeSharesOfQuAreZero)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU, e + 1, e + 1).returnCode, LOCQ_OK);
    LOCQ::GetFreeShares_output f = t.freeShares(a, quAsset());
    EXPECT_EQ(f.managed, 0);
    EXPECT_EQ(f.locked, 0);
    EXPECT_EQ(f.free, 0);
}

// ---------------------------------------------------------------- share locks

TEST(ContractLocq, SharesNeedTwoStepsAndOnlyFreeSharesMove)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    EXPECT_EQ(t.qxTransfer(t.token, t.tokenIssuer, 200000, a), 200000);

    // Not managed by LOCQ yet
    EXPECT_EQ(t.lockShares(t.token, a, b, 60000, e, e).returnCode, LOCQ_ERROR_NOT_ENOUGH_FREE_SHARES);

    EXPECT_EQ(t.toLock(t.token, a, 100000), 100000);
    EXPECT_EQ(t.freeShares(a, t.token).free, 100000);

    LOCQ::LockShares_output out = t.lockShares(t.token, a, b, 60000, e, e);
    EXPECT_EQ(out.returnCode, LOCQ_OK);
    LOCQ::GetFreeShares_output f = t.freeShares(a, t.token);
    EXPECT_EQ(f.managed, 100000);
    EXPECT_EQ(f.locked, 60000);
    EXPECT_EQ(f.free, 40000);

    // Locked shares cannot be locked again or released
    EXPECT_EQ(t.lockShares(t.token, a, b, 50000, e, e).returnCode, LOCQ_ERROR_NOT_ENOUGH_FREE_SHARES);
    EXPECT_EQ(t.release(t.token, a, 40001), 0);
    EXPECT_EQ(t.release(t.token, a, 40000, 99), 0);
    sint64 before = getBalance(a);
    EXPECT_EQ(t.release(t.token, a, 40000, 150), (sint64)(40000));
    EXPECT_EQ(getBalance(a), before + 50);
    EXPECT_EQ(t.sharesUnder(t.token, a, QX_CONTRACT_INDEX), 140000);
    EXPECT_EQ(t.sharesUnder(t.token, a, LOCQ_CONTRACT_INDEX), 60000);

    // The locked shares stay with the locker and cannot be moved on QX
    EXPECT_LE(t.qxTransfer(t.token, a, 140001, b), 0);

    t.endEpoch();
    EXPECT_EQ(t.sharesUnder(t.token, a, LOCQ_CONTRACT_INDEX), 0);
    EXPECT_EQ(t.sharesUnder(t.token, b, LOCQ_CONTRACT_INDEX), 60000);
    EXPECT_EQ(t.freeShares(b, t.token).free, 60000);
    EXPECT_FALSE(t.stats(t.token).exists);

    // The recipient takes the shares to QX
    EXPECT_EQ(t.release(t.token, b, 60000), (sint64)(60000));
    EXPECT_EQ(t.sharesUnder(t.token, b, QX_CONTRACT_INDEX), 60000);
    t.checkConsistency();
}

TEST(ContractLocq, MinimumIsPercentOfCurrentSupply)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    t.giveAndManage(a, 300000);

    // 5 percent of 1,000,000
    EXPECT_EQ(t.lockShares(t.token, a, b, 49999, e, e).returnCode, LOCQ_ERROR_BELOW_MINIMUM);

    // Burning 100,000 lowers the supply to 900,000 and the minimum to 45,000
    EXPECT_EQ(t.qxTransfer(t.token, t.tokenIssuer, 100000, NULL_ID), 100000);
    EXPECT_EQ(numberOfShares(t.token), 900000);
    EXPECT_EQ(t.lockShares(t.token, a, b, 44999, e, e).returnCode, LOCQ_ERROR_BELOW_MINIMUM);
    EXPECT_EQ(t.lockShares(t.token, a, b, 45000, e, e).returnCode, LOCQ_OK);
}

TEST(ContractLocq, SelfLockVesting)
{
    ContractTestingLocq t;
    const id a = lockUser(1);
    const uint16 e = t.epoch();
    t.giveAndManage(a, 100000);

    EXPECT_EQ(t.lockShares(t.token, a, a, 60000, e, e + 2).returnCode, LOCQ_OK);
    EXPECT_EQ(t.freeShares(a, t.token).free, 40000);
    LOCQ::GetAssetStats_output s = t.stats(t.token);
    EXPECT_EQ(s.stats.uniqueLockers, 1ULL);
    EXPECT_EQ(s.stats.uniqueRecipients, 1ULL);

    t.endEpoch();
    EXPECT_EQ(t.freeShares(a, t.token).free, 60000);
    EXPECT_EQ(t.stats(t.token).stats.totalLocked, 40000ULL);
    t.endEpoch();
    EXPECT_EQ(t.freeShares(a, t.token).free, 80000);
    t.endEpoch();
    EXPECT_EQ(t.freeShares(a, t.token).free, 100000);
    EXPECT_FALSE(t.stats(t.token).exists);
    EXPECT_EQ(t.sharesUnder(t.token, a, LOCQ_CONTRACT_INDEX), 100000);
    t.checkConsistency();
}

TEST(ContractLocq, UniqueLockersAndRecipients)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2), c = lockUser(3), d = lockUser(4);
    const uint16 e = t.epoch();
    t.giveAndManage(a, 200000);
    t.giveAndManage(d, 100000);

    EXPECT_EQ(t.lockShares(t.token, a, b, 50000, e + 3, e + 3).returnCode, LOCQ_OK);
    EXPECT_EQ(t.lockShares(t.token, a, c, 50000, e, e).returnCode, LOCQ_OK);
    EXPECT_EQ(t.lockShares(t.token, d, b, 50000, e + 3, e + 3).returnCode, LOCQ_OK);
    EXPECT_EQ(t.lockQuPaid(a, c, MIN_QU, e + 1, e + 1).returnCode, LOCQ_OK);

    LOCQ::GetAssetStats_output s = t.stats(t.token);
    EXPECT_EQ(s.stats.lockCount, 3ULL);
    EXPECT_EQ(s.stats.totalLocked, 150000ULL);
    EXPECT_EQ(s.stats.uniqueLockers, 2ULL);    // a, d
    EXPECT_EQ(s.stats.uniqueRecipients, 2ULL); // b, c
    EXPECT_EQ(t.stats(quAsset()).stats.lockCount, 1ULL);
    EXPECT_EQ(t.assets().count, 2ULL);

    LOCQ::GetLocksOf_output ofA = t.getLocksOf(a);
    EXPECT_EQ(ofA.count, 3ULL);
    EXPECT_EQ(t.getLocksOf(b).count, 2ULL);
    EXPECT_EQ(t.getLocksOf(c).count, 2ULL);

    t.endEpoch(); // a -> c token lock ends
    s = t.stats(t.token);
    EXPECT_EQ(s.stats.lockCount, 2ULL);
    EXPECT_EQ(s.stats.uniqueLockers, 2ULL);
    EXPECT_EQ(s.stats.uniqueRecipients, 1ULL);
    t.endEpoch(); // QU lock ends
    EXPECT_FALSE(t.stats(quAsset()).exists);
    EXPECT_EQ(t.assets().count, 1ULL);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.assets().count, 0ULL);
    EXPECT_EQ(t.lockState()->participants.population(), 0ULL);
    t.checkConsistency();
}

TEST(ContractLocq, ContractSharesKeepDividendsWithTheLocker)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2), c = lockUser(3);
    const uint16 e = t.epoch();
    std::vector<std::pair<m256i, unsigned int>> shares{ { a, 676 } };
    issueContractShares(LOCQ_CONTRACT_INDEX, shares);
    const Asset lockShare{ NULL_ID, LOCQ_ASSET_NAME };

    EXPECT_EQ(t.toLock(lockShare, a, 100), 100);
    // 5 percent of 676 = 33.8
    EXPECT_EQ(t.lockShares(lockShare, a, b, 33, e + 1, e + 1).returnCode, LOCQ_ERROR_BELOW_MINIMUM);
    EXPECT_EQ(t.lockShares(lockShare, a, b, 34, e + 1, e + 1).returnCode, LOCQ_OK);

    // Revenue of this epoch: fee of 2 epochs + QU lock fee of 1 epoch
    EXPECT_EQ(t.lockQuPaid(c, b, MIN_QU, e, e).returnCode, LOCQ_OK);
    const sint64 revenue = 3 * FEE;
    const sint64 before = getBalance(a);
    t.endEpoch();
    // a owns all 676 shares, 34 of them locked: dividends for all of them
    EXPECT_EQ(getBalance(a) - before, (revenue / 2 / 676) * 676);

    t.endEpoch();
    EXPECT_EQ(t.sharesUnder(lockShare, b, LOCQ_CONTRACT_INDEX), 34);
    EXPECT_EQ(t.release(lockShare, b, 34), (sint64)(34));
    EXPECT_EQ(t.sharesUnder(lockShare, b, QX_CONTRACT_INDEX), 34);
}

// ---------------------------------------------------------------- revenue

TEST(ContractLocq, RevenueSplit)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2), sh = lockUser(3);
    const uint16 e = t.epoch();
    std::vector<std::pair<m256i, unsigned int>> shares{ { sh, 676 } };
    issueContractShares(LOCQ_CONTRACT_INDEX, shares);
    increaseEnergy(sh, 1);

    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU, e + 9, e + 9).returnCode, LOCQ_OK); // fee 100M
    const sint64 shBefore = getBalance(sh);
    t.endEpochLockOnly();

    // 50 percent: 50,000,000 / 676 = 73,964 per share
    EXPECT_EQ(getBalance(sh) - shBefore, 73964LL * 676);
    // 25 percent to BITEDAO
    EXPECT_EQ(getBalance(DAO_SELF), 25000000);
    // the rest is burned, the locked QU stays
    EXPECT_EQ(getBalance(LOCQ_SELF), (sint64)MIN_QU);
    EXPECT_EQ(t.info().totalBurned, (uint64)(100000000 - 73964LL * 676 - 25000000));
    EXPECT_EQ(t.info().totalFees, 100000000ULL);
}

// LOCQ shares sent to LOCQ itself: their dividend comes back and is burned, and is counted only once.
TEST(ContractLocq, OwnSharesHeldByLocq)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2), sh = lockUser(3);
    const uint16 e = t.epoch();
    std::vector<std::pair<m256i, unsigned int>> shares{ { sh, 666 }, { LOCQ_SELF, 10 } };
    issueContractShares(LOCQ_CONTRACT_INDEX, shares);
    increaseEnergy(sh, 1);

    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU, e + 9, e + 9).returnCode, LOCQ_OK); // fee 100M
    const sint64 shBefore = getBalance(sh);
    t.endEpochLockOnly();

    EXPECT_EQ(getBalance(sh) - shBefore, 73964LL * 666);
    EXPECT_EQ(getBalance(DAO_SELF), 25000000);
    EXPECT_EQ(getBalance(LOCQ_SELF), (sint64)MIN_QU);
    EXPECT_EQ(t.info().totalDistributedToShareholders, 73964ULL * 666);
    EXPECT_EQ(t.info().totalBurned, (uint64)(100000000 - 73964LL * 666 - 25000000));
}

// ---------------------------------------------------------------- DAO

TEST(ContractLocq, SettingsAreRegisteredInDao)
{
    ContractTestingLocq t;
    BITEDAO::GetRegisteredSettings_output output = t.daoRegistered();

    int found = 0;
    for (uint64 i = 0; i < output.count; i++)
    {
        BITEDAO::RegisteredSetting r = output.entries.get(i);
        if (r.contractIndex != LOCQ_CONTRACT_INDEX)
            continue;
        found++;
        if (r.settingNumber == LOCQ_SETTING_FEE_PER_EPOCH)
        {
            EXPECT_EQ(r.lower, 1000000);
            EXPECT_EQ(r.upper, 100000000);
        }
        if (r.settingNumber == LOCQ_SETTING_MIN_QU)
        {
            EXPECT_EQ(r.lower, 1000000000LL);
            EXPECT_EQ(r.upper, 100000000000LL);
        }
        if (r.settingNumber == LOCQ_SETTING_MIN_PERMILLE)
        {
            EXPECT_EQ(r.lower, 10);
            EXPECT_EQ(r.upper, 200);
        }
        EXPECT_FALSE(r.hasValue);
    }
    EXPECT_EQ(found, 3);
}

TEST(ContractLocq, DaoDecisionChangesTheFee)
{
    ContractTestingLocq t;
    const id member = lockUser(1);

    // A BITE holder joins BITEDAO
    t.stakeInDao(member, 100000000);
    t.endEpoch();

    // Outside the bounds of LOCQ or not a LOCQ setting: rejected by the DAO
    EXPECT_EQ(t.daoPropose(member, LOCQ_SETTING_FEE_PER_EPOCH, 200000000).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(t.daoPropose(member, 3, 1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);

    BITEDAO::SubmitProposal_output p = t.daoPropose(member, LOCQ_SETTING_FEE_PER_EPOCH, 20000000);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    EXPECT_EQ(t.info().feePerEpoch, FEE);
    t.endEpoch(); // DAO counts, LOCQ reads the decision at the beginning of the next epoch
    EXPECT_EQ(t.info().feePerEpoch, 20000000);

    // The new fee applies to new locks
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQu(lockUser(2), lockUser(3), MIN_QU, e, e, (sint64)MIN_QU + FEE).returnCode, LOCQ_ERROR_INSUFFICIENT_FEE);
    EXPECT_EQ(t.lockQu(lockUser(2), lockUser(3), MIN_QU, e, e, (sint64)MIN_QU + 20000000).returnCode, LOCQ_OK);
}

TEST(ContractLocq, DaoDecisionsChangeTheMinimums)
{
    ContractTestingLocq t;
    const id member = lockUser(1);
    t.stakeInDao(member, 100000000);
    t.endEpoch();

    // Minimum QU lock
    BITEDAO::SubmitProposal_output p = t.daoPropose(member, LOCQ_SETTING_MIN_QU, 5000000000LL);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().minQu, 5000000000LL);
    EXPECT_EQ(t.info().minPermille, LOCQ_DEFAULT_MIN_PERMILLE);

    // Minimum share lock in permille of the supply
    p = t.daoPropose(member, LOCQ_SETTING_MIN_PERMILLE, 100);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().minPermille, 100);
    EXPECT_EQ(t.info().minQu, 5000000000LL);

    // The new minimums apply to new locks
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQuPaid(lockUser(2), lockUser(3), 5000000000ULL, e, e).returnCode, LOCQ_OK);
    EXPECT_EQ(t.lockQuPaid(lockUser(2), lockUser(3), 4999999999ULL, e, e).returnCode, LOCQ_ERROR_BELOW_MINIMUM);
}

TEST(ContractLocq, WorksWhenDaoIsUnavailable)
{
    ContractTestingLocq t;
    setContractFeeReserve(BITEDAO_CONTRACT_INDEX, 0);
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQuPaid(lockUser(1), lockUser(2), MIN_QU, e, e + 1).returnCode, LOCQ_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(getBalance(lockUser(2)), (sint64)MIN_QU);
    EXPECT_EQ(t.info().feePerEpoch, FEE);
    t.checkConsistency();
}

// ---------------------------------------------------------------- shareholders

static const id LSH1 = lockUser(201);
static const id LSH2 = lockUser(202);
static const id LSH3 = lockUser(203);

class ContractTestingLocqShareholders : public ContractTestingLocq
{
public:
    ContractTestingLocqShareholders()
    {
        std::vector<std::pair<m256i, unsigned int>> shares{ { LSH1, 400 }, { LSH2, 200 }, { LSH3, 76 } };
        issueContractShares(LOCQ_CONTRACT_INDEX, shares);
        increaseEnergy(LSH1, 1000);
        increaseEnergy(LSH2, 1000);
        increaseEnergy(LSH3, 1000);
    }

    uint16 shPropose(const id& who, uint64 variable, sint64 value)
    {
        LOCQ::ProposalDataT input;
        setMemory(input, 0);
        input.epoch = system.epoch;
        input.type = ProposalTypes::VariableYesNo;
        input.data.variableOptions.variable = variable;
        input.data.variableOptions.value = value;
        uint16 output;
        increaseEnergy(who, LOCQ_SHAREHOLDER_PROPOSAL_FEE);
        invokeUserProcedure(LOCQ_CONTRACT_INDEX, 65534, input, output, who, LOCQ_SHAREHOLDER_PROPOSAL_FEE);
        return output;
    }

    void shVote(const id& who, uint16 proposalIndex, sint64 voteValue)
    {
        LOCQ::GetShareholderProposal_input pin{ proposalIndex };
        LOCQ::GetShareholderProposal_output pout;
        callFunction(LOCQ_CONTRACT_INDEX, 65533, pin, pout);
        ProposalSingleVoteDataV1 input{ proposalIndex, pout.proposal.type, pout.proposal.tick, voteValue };
        LOCQ::SetShareholderVotes_output output;
        invokeUserProcedure(LOCQ_CONTRACT_INDEX, 65535, input, output, who, 0, false);
        EXPECT_TRUE(output);
    }

    void pass(uint64 variable, sint64 value)
    {
        uint16 idx = shPropose(LSH1, variable, value);
        EXPECT_NE((int)idx, (int)INVALID_PROPOSAL_INDEX);
        shVote(LSH1, idx, 1);
        shVote(LSH2, idx, 1);
        shVote(LSH3, idx, 1);
        endEpoch();
    }
};

TEST(ContractLocq, ShareholdersChangeBounds)
{
    ContractTestingLocqShareholders t;

    // Lowering the fee upper bound below the current fee moves the fee down and updates the DAO registry
    t.pass(LOCQ_SH_VAR_FEE_UPPER, 5000000);
    EXPECT_EQ(t.info().feeUpper, 5000000);
    EXPECT_EQ(t.info().feePerEpoch, 5000000);

    BITEDAO::GetRegisteredSettings_output output = t.daoRegistered();
    bool found = false;
    for (uint64 i = 0; i < output.count; i++)
    {
        BITEDAO::RegisteredSetting r = output.entries.get(i);
        if (r.contractIndex == LOCQ_CONTRACT_INDEX && r.settingNumber == LOCQ_SETTING_FEE_PER_EPOCH)
        {
            found = true;
            EXPECT_EQ(r.upper, 5000000);
        }
    }
    EXPECT_TRUE(found);

    // Hard limits are kept
    t.pass(LOCQ_SH_VAR_FEE_LOWER, LOCQ_ABSOLUTE_MIN_FEE - 1);
    EXPECT_EQ(t.info().feeLower, 1000000);
    t.pass(LOCQ_SH_VAR_MIN_PERMILLE_UPPER, 1001);
    EXPECT_EQ(t.info().minPermilleUpper, 200);
    t.pass(LOCQ_SH_VAR_MIN_QU_LOWER, 20000000000LL); // above current 10B: value follows
    EXPECT_EQ(t.info().minQuLower, 20000000000LL);
    EXPECT_EQ(t.info().minQu, 20000000000LL);
    t.pass(LOCQ_SH_VAR_MIN_PERMILLE_LOWER, 100);
    EXPECT_EQ(t.info().minPermille, 100);

    // Two decisions of the same epoch give the same result in any order: fee range 1M-5M moves to 20M-30M ...
    uint16 i1 = t.shPropose(LSH1, LOCQ_SH_VAR_FEE_LOWER, 20000000);
    uint16 i2 = t.shPropose(LSH2, LOCQ_SH_VAR_FEE_UPPER, 30000000);
    for (const id& sh : { LSH1, LSH2, LSH3 })
    {
        t.shVote(sh, i1, 1);
        t.shVote(sh, i2, 1);
    }
    t.endEpoch();
    EXPECT_EQ(t.info().feeLower, 20000000);
    EXPECT_EQ(t.info().feeUpper, 30000000);
    EXPECT_EQ(t.info().feePerEpoch, 20000000);
    // ... and back down to 2M-3M, upper first this time
    i1 = t.shPropose(LSH1, LOCQ_SH_VAR_FEE_UPPER, 3000000);
    i2 = t.shPropose(LSH2, LOCQ_SH_VAR_FEE_LOWER, 2000000);
    for (const id& sh : { LSH1, LSH2, LSH3 })
    {
        t.shVote(sh, i1, 1);
        t.shVote(sh, i2, 1);
    }
    t.endEpoch();
    EXPECT_EQ(t.info().feeLower, 2000000);
    EXPECT_EQ(t.info().feeUpper, 3000000);
    EXPECT_EQ(t.info().feePerEpoch, 3000000);
}

// ---------------------------------------------------------------- more cases

// BITEDAO cannot receive (error state): its 25 percent is burned, locked QU is not touched.
TEST(ContractLocq, DaoPartIsBurnedWhenDaoCannotReceive)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQuPaid(a, b, MIN_QU, e + 3, e + 3).returnCode, LOCQ_OK); // fee 40M is revenue

    contractError[BITEDAO_CONTRACT_INDEX] = ContractErrorTooManyActions;
    t.endEpochLockOnly();
    contractError[BITEDAO_CONTRACT_INDEX] = NoContractError;

    EXPECT_EQ(getBalance(DAO_SELF), 0);
    EXPECT_EQ(t.info().totalSentToDao, 0ULL);
    EXPECT_EQ(t.info().totalLockedQu, MIN_QU);
    EXPECT_EQ(getBalance(LOCQ_SELF), (sint64)MIN_QU);
    EXPECT_EQ(t.getLock(1).lock.remaining, MIN_QU);
    t.checkConsistency();
}

// A wallet can lock QU to itself (vesting of own funds).
TEST(ContractLocq, SelfQuLock)
{
    ContractTestingLocq t;
    const id a = lockUser(1);
    const uint16 e = t.epoch();
    EXPECT_EQ(t.lockQuPaid(a, a, MIN_QU, e, e + 1).returnCode, LOCQ_OK);
    EXPECT_EQ(getBalance(a), 0);
    LOCQ::GetAssetStats_output s = t.stats(quAsset());
    EXPECT_EQ(s.stats.uniqueLockers, 1ULL);
    EXPECT_EQ(s.stats.uniqueRecipients, 1ULL);
    EXPECT_EQ(t.getLocksOf(a).count, 1ULL); // listed once although locker and recipient

    t.endEpoch();
    EXPECT_EQ(getBalance(a), (sint64)(MIN_QU / 2));
    t.endEpoch();
    EXPECT_EQ(getBalance(a), (sint64)MIN_QU);
    EXPECT_FALSE(t.getLock(1).exists);
    EXPECT_FALSE(t.stats(quAsset()).exists);
    t.checkConsistency();
}

// Paging: exactly one full page ends the list; one more entry needs a second page.
TEST(ContractLocq, PagingBoundaries)
{
    ContractTestingLocq t;
    const id a = lockUser(1);
    const uint16 e = t.epoch();

    for (uint64 i = 0; i < LOCQ_PAGE; i++)
        EXPECT_EQ(t.lockQuPaid(a, lockUser(100 + i), MIN_QU, e, e).returnCode, LOCQ_OK);
    EXPECT_EQ(t.lockQuPaid(lockUser(2), lockUser(3), MIN_QU, e, e).returnCode, LOCQ_OK); // not a's lock

    LOCQ::GetLocksOf_output of = t.getLocksOf(a);
    EXPECT_EQ(of.count, LOCQ_PAGE);
    EXPECT_EQ(of.nextIndex, NULL_INDEX);
    EXPECT_EQ(t.lockQuPaid(a, lockUser(200), MIN_QU, e, e).returnCode, LOCQ_OK);
    of = t.getLocksOf(a);
    EXPECT_EQ(of.count, LOCQ_PAGE);
    EXPECT_NE(of.nextIndex, NULL_INDEX);
    LOCQ::GetLocksOf_output of2 = t.getLocksOf(a, of.nextIndex);
    EXPECT_EQ(of2.count, 1ULL);
    EXPECT_EQ(of2.nextIndex, NULL_INDEX);

    // 34 locks in all: two pages of GetLocks
    LOCQ::GetLocks_output all = t.getLocks();
    EXPECT_EQ(all.count, LOCQ_PAGE);
    EXPECT_EQ(t.getLocks(all.nextIndex).count, 2ULL);

    // Assets: QU plus 31 tokens = 32 entries in one page, one more token needs a second page
    const id issuer = lockUser(5000), holder = lockUser(5001);
    increaseEnergy(issuer, 40000000000LL);
    for (int i = 0; i < 32; i++)
    {
        char name[8] = { 'T', 'K', (char)('0' + i / 10), (char)('0' + i % 10), 0, 0, 0, 0 };
        const Asset asset{ issuer, assetNameFromString(name) };
        EXPECT_EQ(t.issueQxAsset(issuer, asset.assetName, TOKEN_SUPPLY), TOKEN_SUPPLY);
        EXPECT_EQ(t.toLock(asset, issuer, 50000), 50000);
        EXPECT_EQ(t.lockShares(asset, issuer, holder, 50000, e, e).returnCode, LOCQ_OK);
        if (i == 30)
        {
            LOCQ::GetAssets_output as = t.assets();
            EXPECT_EQ(as.count, LOCQ_PAGE);
            EXPECT_EQ(as.nextIndex, NULL_INDEX);
        }
    }
    LOCQ::GetAssets_output as = t.assets();
    EXPECT_EQ(as.count, LOCQ_PAGE);
    EXPECT_NE(as.nextIndex, NULL_INDEX);
    EXPECT_EQ(t.assets(as.nextIndex).count, 1ULL);
    t.checkConsistency();
}

// A small share amount over many epochs: the parts are 0 until the end epoch, which unlocks everything.
TEST(ContractLocq, SmallShareAmountUnlocksAtTheEnd)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    const Asset tiny{ t.tokenIssuer, assetNameFromString("TINY") };
    increaseEnergy(t.tokenIssuer, 2000000000LL);
    EXPECT_EQ(t.issueQxAsset(t.tokenIssuer, tiny.assetName, 100), 100);
    EXPECT_EQ(t.qxTransfer(tiny, t.tokenIssuer, 5, a), 5);
    EXPECT_EQ(t.toLock(tiny, a, 5), 5);
    EXPECT_EQ(t.lockShares(tiny, a, b, 5, e, e + 9).returnCode, LOCQ_OK); // 5 percent of 100 over 10 epochs

    LOCQ::GetSchedule_output sch = t.schedule(tiny, e);
    EXPECT_EQ(sch.amounts.get(0), 0ULL);
    EXPECT_EQ(sch.amounts.get(9), 5ULL);
    for (int i = 0; i < 9; i++)
    {
        t.endEpoch();
        EXPECT_EQ(t.sharesUnder(tiny, b, LOCQ_CONTRACT_INDEX), 0);
        EXPECT_EQ(t.getLock(1).lock.remaining, 5ULL);
    }
    t.endEpoch();
    EXPECT_EQ(t.sharesUnder(tiny, b, LOCQ_CONTRACT_INDEX), 5);
    EXPECT_FALSE(t.getLock(1).exists);
    t.checkConsistency();
}

// ReleaseShares: invalid input, QX unavailable and a changed QX fee are handled and refunded.
// The locked amount shrinks with every part sent to the recipient. Shares the locker brings to LOCQ
// later, without locking them, are free and can leave; locked shares never can.
TEST(ContractLocq, LockedAmountShrinksAndNewSharesAreFree)
{
    ContractTestingLocq t;
    const id a = lockUser(1), b = lockUser(2);
    const uint16 e = t.epoch();
    t.giveAndManage(a, 100000);
    EXPECT_EQ(t.lockShares(t.token, a, b, 100000, e, e + 9).returnCode, LOCQ_OK); // 10,000 per epoch
    EXPECT_EQ(t.freeShares(a, t.token).locked, 100000);

    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.sharesUnder(t.token, b, LOCQ_CONTRACT_INDEX), 20000);
    EXPECT_EQ(t.freeShares(a, t.token).managed, 80000);
    EXPECT_EQ(t.freeShares(a, t.token).locked, 80000);
    EXPECT_EQ(t.freeShares(a, t.token).free, 0);
    EXPECT_EQ(t.release(t.token, a, 1), 0); // nothing free

    // 50,000 more, not locked: free
    t.giveAndManage(a, 50000);
    EXPECT_EQ(t.freeShares(a, t.token).managed, 130000);
    EXPECT_EQ(t.freeShares(a, t.token).free, 50000);
    EXPECT_EQ(t.release(t.token, a, 50001), 0);
    EXPECT_EQ(t.release(t.token, a, 50000), 50000);
    EXPECT_EQ(t.freeShares(a, t.token).managed, 80000);
    EXPECT_EQ(t.freeShares(a, t.token).locked, 80000);

    // What the recipient got is free for the recipient
    EXPECT_EQ(t.freeShares(b, t.token).free, 20000);
    EXPECT_EQ(t.release(t.token, b, 20000), 20000);
    t.checkConsistency();
}

TEST(ContractLocq, ReleaseSharesErrors)
{
    ContractTestingLocq t;
    const id a = lockUser(1);
    t.giveAndManage(a, 100000);

    sint64 before = getBalance(a);
    EXPECT_EQ(t.release(t.token, a, 0), 0);
    EXPECT_EQ(t.release(quAsset(), a, 10), 0);
    EXPECT_EQ(t.release(t.token, a, 100001), 0);
    EXPECT_EQ(getBalance(a), before + 300); // the helper adds 100 each time, all refunded

    // Not to LOCQ itself
    EXPECT_EQ(t.release(t.token, a, 10, 100, LOCQ_CONTRACT_INDEX), 0);
    // A contract index above 16 bits is not cut to QX
    EXPECT_EQ(t.release(t.token, a, 10, 100, 65536 + QX_CONTRACT_INDEX), 0);
    EXPECT_EQ(t.sharesUnder(t.token, a, LOCQ_CONTRACT_INDEX), 100000);

    // QX raises its transfer fee: the caller pays whatever QX asks, the rest is refunded
    t.setQxTransferFee(500);
    EXPECT_EQ(t.release(t.token, a, 10, 100), 0);
    before = getBalance(a);
    EXPECT_EQ(t.release(t.token, a, 10, 600), (sint64)(10));
    EXPECT_EQ(getBalance(a), before + 100); // 600 given, 500 paid
    EXPECT_EQ(t.sharesUnder(t.token, a, QX_CONTRACT_INDEX), 10);
    EXPECT_EQ(t.sharesUnder(t.token, a, LOCQ_CONTRACT_INDEX), 99990);
}

// A DAO decision that falls outside narrowed bounds is dropped: widening the bounds again does not bring it back.
TEST(ContractLocq, OldDaoDecisionDoesNotComeBack)
{
    ContractTestingLocqShareholders t;
    const id member = lockUser(1);
    t.stakeInDao(member, 100000000);
    t.endEpoch();
    BITEDAO::SubmitProposal_output p = t.daoPropose(member, LOCQ_SETTING_FEE_PER_EPOCH, 20000000);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().feePerEpoch, 20000000);

    t.pass(LOCQ_SH_VAR_FEE_UPPER, 5000000);
    EXPECT_EQ(t.info().feePerEpoch, 5000000);
    t.pass(LOCQ_SH_VAR_FEE_UPPER, 100000000);
    t.endEpoch();
    EXPECT_EQ(t.info().feeUpper, 100000000);
    EXPECT_EQ(t.info().feePerEpoch, 5000000); // not back to 20M without a new vote
}

// ---------------------------------------------------------------- capacity and paging

TEST(ContractLocq, FullCapacity)
{
    ContractTestingLocq t;
    const uint16 e = t.epoch();

    // 4096 locks with different lockers and recipients fill the locks and the participants maps
    for (uint64 i = 0; i < LOCQ_MAX_LOCKS; i++)
    {
        EXPECT_EQ(t.lockQuPaid(lockUser(10000 + i), lockUser(20000 + i), MIN_QU, e, e + (i & 3)).returnCode, LOCQ_OK);
    }
    EXPECT_EQ(t.info().lockCount, LOCQ_MAX_LOCKS);
    EXPECT_EQ(t.lockState()->participants.population(), LOCQ_MAX_PARTICIPANTS);
    LOCQ::GetAssetStats_output s = t.stats(quAsset());
    EXPECT_EQ(s.stats.lockCount, LOCQ_MAX_LOCKS);
    EXPECT_EQ(s.stats.uniqueLockers, LOCQ_MAX_LOCKS);
    EXPECT_EQ(s.stats.uniqueRecipients, LOCQ_MAX_LOCKS);

    const id late = lockUser(99999);
    EXPECT_EQ(t.lockQuPaid(late, lockUser(2), MIN_QU, e, e).returnCode, LOCQ_ERROR_CAPACITY_FULL);
    EXPECT_EQ(getBalance(late), (sint64)MIN_QU + FEE); // refunded

    // Paging over all locks
    uint64 seen = 0;
    sint64 after = NULL_INDEX;
    do
    {
        LOCQ::GetLocks_output page = t.getLocks(after);
        seen += page.count;
        after = page.nextIndex;
    } while (after != NULL_INDEX);
    EXPECT_EQ(seen, LOCQ_MAX_LOCKS);
    t.checkConsistency();

    for (int k = 0; k < 4; k++)
    {
        t.endEpoch();
        t.checkConsistency();
    }
    EXPECT_EQ(t.info().lockCount, 0ULL);
    EXPECT_EQ(t.lockState()->participants.population(), 0ULL);
    EXPECT_EQ(getBalance(lockUser(20000 + 7)), (sint64)MIN_QU);
    EXPECT_EQ(getBalance(LOCQ_SELF), 0);

    // Room again after the locks ended
    EXPECT_EQ(t.lockQuPaid(late, lockUser(2), MIN_QU, t.epoch(), t.epoch()).returnCode, LOCQ_OK);
}

TEST(ContractLocq, SchedulePaging)
{
    ContractTestingLocq t;
    const uint16 e = t.epoch();
    // 100 parts of 100M, the last one with the remainder of 5
    EXPECT_EQ(t.lockQuPaid(lockUser(1), lockUser(2), 10000000005ULL, e, e + 99).returnCode, LOCQ_OK);

    uint64 total = 0;
    uint16 from = e;
    LOCQ::GetSchedule_output page;
    do
    {
        page = t.schedule(quAsset(), from);
        for (uint64 i = 0; i < LOCQ_SCHEDULE_EPOCHS; i++)
            total += page.amounts.get(i);
        from = from + LOCQ_SCHEDULE_EPOCHS;
    } while (from <= page.lastEpoch);
    EXPECT_EQ(page.lastEpoch, e + 99);
    EXPECT_EQ(total, 10000000005ULL);
    EXPECT_EQ(t.schedule(quAsset(), e).amounts.get(0), 100000000ULL);
    EXPECT_EQ(t.schedule(quAsset(), e + 64).amounts.get(35), 100000005ULL);
}

// ---------------------------------------------------------------- transaction and function formats
// Pins the byte layout documented for wallets, sites and qubic-cli. A change here must update the documentation.

TEST(ContractLocq, InterfaceLayout)
{
    // Procedures
    EXPECT_EQ(sizeof(LOCQ::LockQu_input), 48);
    EXPECT_EQ(offsetof(LOCQ::LockQu_input, amount), 32);
    EXPECT_EQ(offsetof(LOCQ::LockQu_input, startEpoch), 40);
    EXPECT_EQ(offsetof(LOCQ::LockQu_input, endEpoch), 42);
    EXPECT_EQ(sizeof(LOCQ::LockQu_output), 16);
    EXPECT_EQ(offsetof(LOCQ::LockQu_output, returnCode), 8);
    EXPECT_EQ(sizeof(LOCQ::LockShares_input), 88);
    EXPECT_EQ(offsetof(LOCQ::LockShares_input, recipient), 40);
    EXPECT_EQ(offsetof(LOCQ::LockShares_input, amount), 72);
    EXPECT_EQ(offsetof(LOCQ::LockShares_input, startEpoch), 80);
    EXPECT_EQ(offsetof(LOCQ::LockShares_input, endEpoch), 82);
    EXPECT_EQ(sizeof(LOCQ::LockShares_output), 16);
    EXPECT_EQ(sizeof(LOCQ::TransferShareManagementRights_input), sizeof(QX::TransferShareManagementRights_input)); // same layout as QX
    EXPECT_EQ(offsetof(LOCQ::TransferShareManagementRights_input, numberOfShares), 40);
    EXPECT_EQ(offsetof(LOCQ::TransferShareManagementRights_input, newManagingContractIndex), 48);
    EXPECT_EQ(sizeof(LOCQ::TransferShareManagementRights_output), sizeof(QX::TransferShareManagementRights_output));

    // Functions
    EXPECT_EQ(sizeof(LOCQ::GetInfo_output), 136);
    EXPECT_EQ(offsetof(LOCQ::GetInfo_output, lockCount), 72);
    EXPECT_EQ(offsetof(LOCQ::GetInfo_output, totalBurned), 128);
    EXPECT_EQ(sizeof(LOCQ::LockData), 128);
    EXPECT_EQ(offsetof(LOCQ::LockData, recipient), 32);
    EXPECT_EQ(offsetof(LOCQ::LockData, issuer), 64);
    EXPECT_EQ(offsetof(LOCQ::LockData, assetName), 96);
    EXPECT_EQ(offsetof(LOCQ::LockData, amount), 104);
    EXPECT_EQ(offsetof(LOCQ::LockData, remaining), 112);
    EXPECT_EQ(offsetof(LOCQ::LockData, startEpoch), 120);
    EXPECT_EQ(offsetof(LOCQ::LockData, endEpoch), 122);
    EXPECT_EQ(sizeof(LOCQ::GetLock_input), 8);
    EXPECT_EQ(sizeof(LOCQ::GetLock_output), 136);
    EXPECT_EQ(offsetof(LOCQ::GetLock_output, exists), 128);
    EXPECT_EQ(sizeof(LOCQ::LockView), 136);
    EXPECT_EQ(offsetof(LOCQ::LockView, lockId), 128);
    EXPECT_EQ(sizeof(LOCQ::GetLocks_input), 8);
    EXPECT_EQ(sizeof(LOCQ::GetLocks_output), 4368);
    EXPECT_EQ(offsetof(LOCQ::GetLocks_output, count), 4352);
    EXPECT_EQ(offsetof(LOCQ::GetLocks_output, nextIndex), 4360);
    EXPECT_EQ(sizeof(LOCQ::GetLocksOf_input), 40);
    EXPECT_EQ(offsetof(LOCQ::GetLocksOf_input, afterIndex), 32);
    EXPECT_EQ(sizeof(LOCQ::GetLocksOf_output), 4368);
    EXPECT_EQ(sizeof(LOCQ::GetAssetStats_input), 40);
    EXPECT_EQ(sizeof(LOCQ::AssetStats), 32);
    EXPECT_EQ(sizeof(LOCQ::GetAssetStats_output), 40);
    EXPECT_EQ(offsetof(LOCQ::GetAssetStats_output, exists), 32);
    EXPECT_EQ(sizeof(LOCQ::AssetView), 72);
    EXPECT_EQ(offsetof(LOCQ::AssetView, stats), 40);
    EXPECT_EQ(sizeof(LOCQ::GetAssets_input), 8);
    EXPECT_EQ(sizeof(LOCQ::GetAssets_output), 2320);
    EXPECT_EQ(offsetof(LOCQ::GetAssets_output, count), 2304);
    EXPECT_EQ(offsetof(LOCQ::GetAssets_output, nextIndex), 2312);
    EXPECT_EQ(sizeof(LOCQ::GetSchedule_input), 48);
    EXPECT_EQ(offsetof(LOCQ::GetSchedule_input, fromEpoch), 40);
    EXPECT_EQ(sizeof(LOCQ::GetSchedule_output), 520);
    EXPECT_EQ(offsetof(LOCQ::GetSchedule_output, fromEpoch), 512);
    EXPECT_EQ(offsetof(LOCQ::GetSchedule_output, lastEpoch), 514);
    EXPECT_EQ(sizeof(LOCQ::GetFreeShares_input), 72);
    EXPECT_EQ(offsetof(LOCQ::GetFreeShares_input, asset), 32);
    EXPECT_EQ(sizeof(LOCQ::GetFreeShares_output), 24);

    // Log messages (only bytes before _terminator are logged)
    EXPECT_EQ(offsetof(LOCQ::Logger, who), 8);
    EXPECT_EQ(offsetof(LOCQ::Logger, lockId), 40);
    EXPECT_EQ(offsetof(LOCQ::Logger, amount), 48);
    EXPECT_EQ(offsetof(LOCQ::Logger, extra), 56);
    EXPECT_EQ(offsetof(LOCQ::Logger, _terminator), 64);
    EXPECT_EQ(offsetof(LOCQ::CreatedLogger, lockId), 8);
    EXPECT_EQ(offsetof(LOCQ::CreatedLogger, lock), 16);
    EXPECT_EQ(offsetof(LOCQ::CreatedLogger, fee), 144);
    EXPECT_EQ(offsetof(LOCQ::CreatedLogger, _terminator), 152);
    EXPECT_EQ(offsetof(LOCQ::ReleasedLogger, wallet), 8);
    EXPECT_EQ(offsetof(LOCQ::ReleasedLogger, issuer), 40);
    EXPECT_EQ(offsetof(LOCQ::ReleasedLogger, assetName), 72);
    EXPECT_EQ(offsetof(LOCQ::ReleasedLogger, numberOfShares), 80);
    EXPECT_EQ(offsetof(LOCQ::ReleasedLogger, _terminator), 88);
    EXPECT_EQ(offsetof(LOCQ::DistributionLogger, revenue), 8);
    EXPECT_EQ(offsetof(LOCQ::DistributionLogger, toShareholders), 16);
    EXPECT_EQ(offsetof(LOCQ::DistributionLogger, toDao), 24);
    EXPECT_EQ(offsetof(LOCQ::DistributionLogger, burned), 32);
    EXPECT_EQ(offsetof(LOCQ::DistributionLogger, _terminator), 40);
}

// Prints the state sizes: the whole state is hashed in every tick that changes it (execution fee analysis).
TEST(ContractLocq, StateSizes)
{
    std::cout << "STATE_SIZE BITEDAO " << sizeof(BITEDAO::StateData) << std::endl;
    std::cout << "STATE_SIZE LOCQ " << sizeof(LOCQ::StateData) << std::endl;
    std::cout << "STATE_SIZE QX " << sizeof(QX::StateData) << std::endl;
    std::cout << "STATE_SIZE MSVAULT " << sizeof(MSVAULT::StateData) << std::endl;
    std::cout << "STATE_SIZE QUTIL " << sizeof(QUTIL::StateData) << std::endl;
    for (unsigned int i = 1; i < contractCount; i++)
        std::cout << "ALL_STATE " << i << " " << contractDescriptions[i].assetName << " " << contractDescriptions[i].stateSize << std::endl;
    EXPECT_LT(sizeof(BITEDAO::StateData) + sizeof(LOCQ::StateData), 4000000ULL);
}
