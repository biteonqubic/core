#define NO_UEFI

#include "contract_testing.h"

namespace
{
class BiteDaoLoggingEnv : public ::testing::Environment
{
public:
    void SetUp() override { __pauseLogMessage(); }
};
::testing::Environment* const biteDaoLoggingEnv = ::testing::AddGlobalTestEnvironment(new BiteDaoLoggingEnv);
}

static const id BITEDAO_TEST_SELF = id(BITEDAO_CONTRACT_INDEX, 0, 0, 0);
static const uint64 BITE_SUPPLY = 10000000000ULL;
static const uint16 TARGET = 5; // stands in for a later contract such as LOCQ

static id daoUser(uint64 i)
{
    return id(i + 100, i * 7 + 3, i + 55, i * 13 + 1);
}

class BiteDaoChecker : public BITEDAO, public BITEDAO::StateData
{
public:
    Asset getBite() const { return bite; }
    uint64 memberCount() const { return members.population(); }
    uint64 getTotalStake() const { return totalStake; }
    bool getMember(const id& who, Member& out) const { return members.get(who, out); }
    sint64 getMinStake() const { return minStake; }
    sint64 getProposalFee() const { return proposalFee; }
    DaoProposal getProposalSlot(sint64 slot) const { return daoProposals.get(slot); }

    void checkTotalStake() const
    {
        uint64 sum = 0;
        for (sint64 idx = members.nextElementIndex(NULL_INDEX); idx != NULL_INDEX; idx = members.nextElementIndex(idx))
        {
            sum += members.value(idx).amount;
            EXPECT_LE(members.value(idx).pending, members.value(idx).amount);
            EXPECT_GT(members.value(idx).amount, 0ULL);
        }
        EXPECT_EQ(sum, totalStake);
    }
};

class ContractTestingBiteDao : protected ContractTesting
{
public:
    id issuer;

    ContractTestingBiteDao()
    {
        initEmptySpectrum();
        initEmptyUniverse();
        system.epoch = contractDescriptions[BITEDAO_CONTRACT_INDEX].constructionEpoch;

        INIT_CONTRACT(QX);
        callSystemProcedure(QX_CONTRACT_INDEX, INITIALIZE);
        INIT_CONTRACT(BITEDAO);
        callSystemProcedure(BITEDAO_CONTRACT_INDEX, INITIALIZE);

        issuer = getState()->getBite().issuer;
        increaseEnergy(issuer, 2000000000ULL);
        EXPECT_EQ(issueQxAsset(issuer, BITEDAO_BITE_ASSET_NAME, (sint64)BITE_SUPPLY), (sint64)BITE_SUPPLY);

        for (uint16 s = 0; s < 18; s++)
        {
            EXPECT_EQ(registerSetting(id(TARGET, 0, 0, 0), s, 0, 1000000), BITEDAO_OK);
        }
    }

    uint8 registerSetting(const id& caller, uint16 settingNumber, sint64 lower, sint64 upper)
    {
        BITEDAO::RegisterSetting_input input;
        input.lower = lower;
        input.upper = upper;
        input.settingNumber = settingNumber;
        BITEDAO::RegisterSetting_output output;
        increaseEnergy(caller, 1);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 4, input, output, caller, 0);
        return output.returnCode;
    }

    BITEDAO::GetRegisteredSettings_output registered(sint64 afterIndex = NULL_INDEX)
    {
        BITEDAO::GetRegisteredSettings_input input{ afterIndex };
        BITEDAO::GetRegisteredSettings_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 5, input, output);
        return output;
    }

    BiteDaoChecker* getState() { return (BiteDaoChecker*)contractStates[BITEDAO_CONTRACT_INDEX]; }

    void endEpoch()
    {
        callSystemProcedure(BITEDAO_CONTRACT_INDEX, END_EPOCH);
        system.epoch++;
    }

    sint64 issueQxAsset(const id& who, uint64 assetName, sint64 numberOfShares)
    {
        QX::IssueAsset_input input{ assetName, numberOfShares, 0, 0 };
        QX::IssueAsset_output output;
        invokeUserProcedure(QX_CONTRACT_INDEX, 1, input, output, who, 1000000000LL);
        return output.issuedNumberOfShares;
    }

    sint64 qxTransfer(const id& from, sint64 numberOfShares, const id& to)
    {
        QX::TransferShareOwnershipAndPossession_input input;
        QX::TransferShareOwnershipAndPossession_output output;
        input.assetName = BITEDAO_BITE_ASSET_NAME;
        input.issuer = issuer;
        input.newOwnerAndPossessor = to;
        input.numberOfShares = numberOfShares;
        increaseEnergy(from, 100);
        invokeUserProcedure(QX_CONTRACT_INDEX, 2, input, output, from, 100);
        return output.transferredNumberOfShares;
    }

    // Real staking: holder moves management rights of BITE from QX to BITEDAO.
    sint64 stake(const id& who, sint64 numberOfShares)
    {
        QX::TransferShareManagementRights_input input;
        QX::TransferShareManagementRights_output output;
        input.asset.assetName = BITEDAO_BITE_ASSET_NAME;
        input.asset.issuer = issuer;
        input.newManagingContractIndex = BITEDAO_CONTRACT_INDEX;
        input.numberOfShares = numberOfShares;
        increaseEnergy(who, 1);
        invokeUserProcedure(QX_CONTRACT_INDEX, 9, input, output, who, 0);
        return output.transferredNumberOfShares;
    }

    void giveAndStake(const id& who, uint64 amount)
    {
        EXPECT_EQ(qxTransfer(issuer, (sint64)amount, who), (sint64)amount);
        EXPECT_EQ(stake(who, (sint64)amount), (sint64)amount);
    }

    sint64 sharesUnder(const id& who, uint16 managingContract)
    {
        return numberOfPossessedShares(BITEDAO_BITE_ASSET_NAME, issuer, who, who, managingContract, managingContract);
    }

    // Leaving BITEDAO: the common TransferShareManagementRights procedure (QX fee 100). Returns the shares moved (0 = refused).
    sint64 unstake(const id& who, uint64 amount, sint64 fee = 100, uint32 toContract = QX_CONTRACT_INDEX)
    {
        BITEDAO::TransferShareManagementRights_input input{ Asset{ issuer, BITEDAO_BITE_ASSET_NAME }, (sint64)amount, toContract };
        BITEDAO::TransferShareManagementRights_output output;
        increaseEnergy(who, fee);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 1, input, output, who, fee);
        return output.transferredNumberOfShares;
    }

    // LOCQ as another contract that takes management rights from BITEDAO and can try to give them back.
    void addLocq()
    {
        system.epoch = contractDescriptions[LOCQ_CONTRACT_INDEX].constructionEpoch;
        INIT_CONTRACT(LOCQ);
        callSystemProcedure(LOCQ_CONTRACT_INDEX, INITIALIZE);
        callSystemProcedure(LOCQ_CONTRACT_INDEX, BEGIN_EPOCH);
    }

    sint64 locqRelease(const id& who, uint64 amount, uint32 toContract, sint64 fee = 100)
    {
        LOCQ::TransferShareManagementRights_input input{ Asset{ issuer, BITEDAO_BITE_ASSET_NAME }, (sint64)amount, toContract };
        LOCQ::TransferShareManagementRights_output output;
        increaseEnergy(who, fee);
        invokeUserProcedure(LOCQ_CONTRACT_INDEX, 3, input, output, who, fee);
        return output.transferredNumberOfShares;
    }

    BITEDAO::SubmitProposal_output propose(const id& who, uint16 targetContract, uint16 settingNumber, sint64 value, sint64 fee = 1000000LL,
        const char* url = "https://github.com/biteonqubic/proposals/1")
    {
        BITEDAO::SubmitProposal_input input;
        setMemory(input, 0);
        for (uint64 i = 0; url[i] && i < 256; i++)
            input.url.set(i, (uint8)url[i]);
        input.value = value;
        input.targetContract = targetContract;
        input.settingNumber = settingNumber;
        BITEDAO::SubmitProposal_output output;
        increaseEnergy(who, fee);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 2, input, output, who, fee);
        return output;
    }

    uint8 vote(const id& who, uint64 slot, uint64 proposalId, uint8 choice, sint64 fee = 10000)
    {
        BITEDAO::Vote_input input{ slot, proposalId, choice };
        BITEDAO::Vote_output output;
        increaseEnergy(who, fee + 1);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 3, input, output, who, fee);
        return output.returnCode;
    }

    BITEDAO::GetInfo_output daoInfo()
    {
        BITEDAO::GetInfo_input input;
        BITEDAO::GetInfo_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 2, input, output);
        return output;
    }

    BITEDAO::GetSetting_output getSetting(uint16 contractIndex, uint16 settingNumber)
    {
        BITEDAO::GetSetting_input input{ contractIndex, settingNumber };
        BITEDAO::GetSetting_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 1, input, output);
        return output;
    }

    BITEDAO::GetMember_output getMember(const id& who)
    {
        BITEDAO::GetMember_input input{ who };
        BITEDAO::GetMember_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 3, input, output);
        return output;
    }

    BITEDAO::GetProposals_output getProposals()
    {
        BITEDAO::GetProposals_input input;
        BITEDAO::GetProposals_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 6, input, output);
        return output;
    }

    BITEDAO::GetProposal_output getProposal(uint64 slot)
    {
        BITEDAO::GetProposal_input input{ slot };
        BITEDAO::GetProposal_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 4, input, output);
        return output;
    }

    BITEDAO::GetHistory_output history()
    {
        BITEDAO::GetHistory_input input;
        BITEDAO::GetHistory_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 7, input, output);
        return output;
    }

    // Finds a proposal in the history by id.
    bool findClosed(uint64 proposalId, BITEDAO::ClosedProposal& out)
    {
        BITEDAO::GetHistory_output h = history();
        for (uint64 i = 0; i < BITEDAO_HISTORY_SIZE; i++)
        {
            if (h.entries.get(i).proposal.proposalId == proposalId)
            {
                out = h.entries.get(i);
                return true;
            }
        }
        return false;
    }
};

// A contract index above BITEDAO, as the contracts that can really call BITEDAO
static const uint16 HIGHER = BITEDAO_CONTRACT_INDEX + 1;

// ---------------------------------------------------------------- staking

TEST(ContractBiteDao, StakeBelowMinimumIsRejected)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    EXPECT_EQ(dao.qxTransfer(dao.issuer, 30000000, a), 30000000);

    EXPECT_LE(dao.stake(a, 14999999), 0);
    EXPECT_EQ(dao.getState()->memberCount(), 0ULL);
    EXPECT_EQ(dao.sharesUnder(a, QX_CONTRACT_INDEX), 30000000);

    EXPECT_EQ(dao.stake(a, 15000000), 15000000);
    EXPECT_EQ(dao.getState()->memberCount(), 1ULL);
    EXPECT_EQ(dao.sharesUnder(a, BITEDAO_CONTRACT_INDEX), 15000000);

    // Top-up below minimum is fine once the total is above it
    EXPECT_EQ(dao.stake(a, 1000), 1000);
    BITEDAO::Member m;
    EXPECT_TRUE(dao.getState()->getMember(a, m));
    EXPECT_EQ(m.amount, 15001000ULL);
    EXPECT_EQ(m.pending, 15001000ULL);
    dao.getState()->checkTotalStake();
}

TEST(ContractBiteDao, StakedBiteCannotBeMovedOnQx)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);
    EXPECT_LE(dao.qxTransfer(a, 50000000, daoUser(2)), 0);
    EXPECT_EQ(dao.sharesUnder(a, BITEDAO_CONTRACT_INDEX), 50000000);
}

TEST(ContractBiteDao, Unstake)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);

    EXPECT_EQ(dao.unstake(daoUser(9), 1), 0);
    EXPECT_EQ(dao.unstake(a, 0), 0);
    EXPECT_EQ(dao.unstake(a, 50000001), 0);
    EXPECT_EQ(dao.unstake(a, 35000001), 0); // would leave just under 15M
    EXPECT_EQ(dao.unstake(a, 10000000, 99), 0);
    EXPECT_EQ(dao.unstake(a, 10000000, 100, BITEDAO_CONTRACT_INDEX), 0); // not to BITEDAO itself
    EXPECT_EQ(dao.unstake(a, 10000000, 100, 65536 + QX_CONTRACT_INDEX), 0); // contract index above 16 bits is not cut to QX

    sint64 before = getBalance(a);
    EXPECT_EQ(dao.unstake(a, 10000000, 500), (sint64)(10000000));
    EXPECT_EQ(getBalance(a), before + 400); // 100 paid to QX, rest refunded
    EXPECT_EQ(dao.sharesUnder(a, QX_CONTRACT_INDEX), 10000000);
    EXPECT_EQ(dao.sharesUnder(a, BITEDAO_CONTRACT_INDEX), 40000000);

    EXPECT_EQ(dao.unstake(a, 40000000), (sint64)(40000000));
    EXPECT_EQ(dao.getState()->memberCount(), 0ULL);
    EXPECT_EQ(dao.getState()->getTotalStake(), 0ULL);
    EXPECT_EQ(dao.sharesUnder(a, QX_CONTRACT_INDEX), 50000000);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
}

// Leaving to a contract other than QX works; coming back directly from that contract is refused (entry only from QX).
TEST(ContractBiteDao, LeaveToOtherContractAndEnterOnlyFromQx)
{
    ContractTestingBiteDao dao;
    dao.addLocq();
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);

    EXPECT_EQ(dao.unstake(a, 10000000, 100, LOCQ_CONTRACT_INDEX), (sint64)(10000000));
    EXPECT_EQ(dao.sharesUnder(a, LOCQ_CONTRACT_INDEX), 10000000);
    EXPECT_EQ(dao.sharesUnder(a, BITEDAO_CONTRACT_INDEX), 40000000);
    EXPECT_EQ(dao.getState()->getTotalStake(), 40000000ULL);

    // From LOCQ straight back to BITEDAO: refused, nothing moves
    EXPECT_EQ(dao.locqRelease(a, 10000000, BITEDAO_CONTRACT_INDEX), 0);
    EXPECT_EQ(dao.sharesUnder(a, LOCQ_CONTRACT_INDEX), 10000000);
    EXPECT_EQ(dao.getState()->getTotalStake(), 40000000ULL);

    // Through QX it comes back
    EXPECT_EQ(dao.locqRelease(a, 10000000, QX_CONTRACT_INDEX), (sint64)(10000000));
    EXPECT_EQ(dao.stake(a, 10000000), (sint64)(10000000));
    EXPECT_EQ(dao.sharesUnder(a, BITEDAO_CONTRACT_INDEX), 50000000);
    EXPECT_EQ(dao.getState()->getTotalStake(), 50000000ULL);
    dao.getState()->checkTotalStake();
}

// Unstake takes the stake of the current epoch first: eligible stake (votes, quorum, revenue) only drops after that.
TEST(ContractBiteDao, PartialUnstakeWithPendingAndEligibleStake)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);
    dao.endEpoch();
    dao.giveAndStake(a, 30000000); // 80M, 30M of it pending

    EXPECT_EQ(dao.unstake(a, 20000000), (sint64)(20000000)); // only pending is taken
    EXPECT_EQ(dao.getMember(a).amount, 60000000ULL);
    EXPECT_EQ(dao.getMember(a).pending, 10000000ULL);
    EXPECT_EQ(dao.getProposals().eligibleStake, 50000000ULL);

    EXPECT_EQ(dao.unstake(a, 20000000), (sint64)(20000000)); // 10M pending and 10M eligible
    EXPECT_EQ(dao.getMember(a).amount, 40000000ULL);
    EXPECT_EQ(dao.getMember(a).pending, 0ULL);
    EXPECT_EQ(dao.getProposals().eligibleStake, 40000000ULL);
    dao.getState()->checkTotalStake();

    // Voting weight and revenue follow the eligible stake
    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 1, 5);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.getProposal(p.slot).voterStake, 40000000ULL);
    increaseEnergy(BITEDAO_TEST_SELF, 1000000);
    const sint64 before = getBalance(a);
    dao.endEpoch();
    EXPECT_EQ(getBalance(a) - before, 700000); // the only eligible member gets the 70 percent
}

// A member below a raised minimum stake keeps all rights; only a partial unstake below the minimum is refused.
TEST(ContractBiteDao, MemberBelowRaisedMinimumStake)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2);
    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 20000000);
    dao.endEpoch();

    BITEDAO::SubmitProposal_output p = dao.propose(a, BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, 30000000);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_EQ(dao.getState()->getMinStake(), 30000000);

    // b (20M) is still a member: proposes, votes, earns
    EXPECT_TRUE(dao.getMember(b).isMember);
    p = dao.propose(b, TARGET, 2, 7);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(dao.vote(b, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    increaseEnergy(BITEDAO_TEST_SELF, 1200000);
    sint64 before = getBalance(b);
    dao.endEpoch();
    EXPECT_EQ(getBalance(b) - before, 140000); // 70 percent of 1.2M by 20M of 120M
    dao.endEpoch(); // b's proposal closes

    // A top-up must reach the new minimum; a partial unstake cannot go below it; leaving fully is always possible
    EXPECT_LE(dao.stake(b, 1000), 0);
    EXPECT_EQ(dao.unstake(b, 1), 0);
    EXPECT_EQ(dao.unstake(b, 20000000), (sint64)(20000000));
    EXPECT_FALSE(dao.getMember(b).isMember);
    dao.getState()->checkTotalStake();
}

// ---------------------------------------------------------------- proposals

TEST(ContractBiteDao, SubmitProposalRules)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);

    // Stake of the current epoch cannot propose yet
    EXPECT_EQ(dao.propose(a, TARGET, 1, 5).returnCode, BITEDAO_ERROR_NOT_ELIGIBLE);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
    dao.endEpoch();

    EXPECT_EQ(dao.propose(daoUser(9), TARGET, 1, 5).returnCode, BITEDAO_ERROR_NOT_MEMBER);
    EXPECT_EQ(dao.propose(a, TARGET, 1, 5, 999999).returnCode, BITEDAO_ERROR_INSUFFICIENT_FEE);
    EXPECT_EQ(dao.propose(a, 0, 1, 5).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(a, BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, 5000000).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(a, BITEDAO_CONTRACT_INDEX, 7, 1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(a, TARGET, 20, 1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);      // not registered
    EXPECT_EQ(dao.propose(a, TARGET, 1, 1000001).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL); // above bound
    EXPECT_EQ(dao.propose(a, TARGET, 1, -1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);      // below bound
    EXPECT_EQ(dao.propose(a, 6, 1, 5).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);            // contract registered nothing
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0); // all refunded

    sint64 before = getBalance(a);
    BITEDAO::SubmitProposal_output out = dao.propose(a, TARGET, 1, 5, 1000005);
    EXPECT_EQ(out.returnCode, BITEDAO_OK);
    EXPECT_EQ(out.proposalId, 1ULL);
    EXPECT_EQ(getBalance(a), before + 5); // fee burned, excess refunded
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);

    EXPECT_EQ(dao.propose(a, TARGET, 1, 6).returnCode, BITEDAO_ERROR_DUPLICATE_PROPOSAL);

    // A member holds at most 1 open proposal
    before = getBalance(a);
    EXPECT_EQ(dao.propose(a, TARGET, 2, 1).returnCode, BITEDAO_ERROR_TOO_MANY_PROPOSALS);
    EXPECT_EQ(getBalance(a), before + 1000000); // refunded in full

    // 31 more members with eligible stake fill all 32 slots
    for (uint16 s = 18; s < 32; s++)
        EXPECT_EQ(dao.registerSetting(id(TARGET, 0, 0, 0), s, 0, 1000000), BITEDAO_OK);
    EXPECT_EQ(dao.registerSetting(id(6, 0, 0, 0), 0, 0, 10), BITEDAO_OK);
    for (uint16 m = 0; m < 32; m++)
    {
        dao.giveAndStake(daoUser(20 + m), 20000000);
    }
    dao.endEpoch(); // the first proposal stays open in its second epoch
    for (uint16 m = 0; m < 31; m++)
    {
        BITEDAO::SubmitProposal_output o = dao.propose(daoUser(20 + m), TARGET, (m == 0) ? 0 : 1 + m, 1);
        EXPECT_EQ(o.returnCode, BITEDAO_OK);
    }
    EXPECT_EQ(dao.propose(daoUser(51), 6, 0, 1).returnCode, BITEDAO_ERROR_NO_PROPOSAL_SLOT);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
}

// A proposer stays until the proposal is closed, so the same BITE cannot open proposals from wallet after wallet.
TEST(ContractBiteDao, ProposerIsLockedUntilProposalCloses)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2);
    dao.giveAndStake(a, 20000000);
    dao.endEpoch();

    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 1, 5);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_TRUE(dao.getMember(a).locked);
    EXPECT_EQ(dao.unstake(a, 20000000), 0);
    EXPECT_EQ(dao.sharesUnder(a, BITEDAO_CONTRACT_INDEX), 20000000);

    // The BITE cannot be moved to another wallet, so b cannot propose with it
    EXPECT_LE(dao.qxTransfer(a, 20000000, b), 0);

    dao.endEpoch();
    EXPECT_EQ(dao.unstake(a, 20000000), 0);
    dao.endEpoch(); // counted
    EXPECT_FALSE(dao.getMember(a).locked);
    EXPECT_EQ(dao.unstake(a, 20000000), (sint64)(20000000));

    // Moved to b and staked: b has to wait an epoch before proposing
    EXPECT_EQ(dao.qxTransfer(a, 20000000, b), 20000000);
    EXPECT_EQ(dao.stake(b, 20000000), 20000000);
    EXPECT_EQ(dao.propose(b, TARGET, 2, 5).returnCode, BITEDAO_ERROR_NOT_ELIGIBLE);
    dao.getState()->checkTotalStake();
}

// Contracts cannot become members: paying them would run their code inside BITEDAO's END_EPOCH.
TEST(ContractBiteDao, ContractsCannotStake)
{
    ContractTestingBiteDao dao;
    const id contract(HIGHER, 0, 0, 0);
    EXPECT_EQ(dao.qxTransfer(dao.issuer, 30000000, contract), 30000000);
    EXPECT_LE(dao.stake(contract, 30000000), 0);
    EXPECT_EQ(dao.getState()->memberCount(), 0ULL);
    EXPECT_EQ(dao.sharesUnder(contract, QX_CONTRACT_INDEX), 30000000);
}

// Contracts register settings and read decisions, they cannot propose.
TEST(ContractBiteDao, ContractsCannotPropose)
{
    ContractTestingBiteDao dao;
    const id target(TARGET, 0, 0, 0);
    sint64 before = getBalance(target);
    EXPECT_EQ(dao.propose(target, TARGET, 0, 7, 500).returnCode, BITEDAO_ERROR_NOT_MEMBER);
    EXPECT_EQ(getBalance(target), before + 500); // refunded
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
}

// ---------------------------------------------------------------- registry

TEST(ContractBiteDao, OnlyContractsRegisterTheirOwnSettings)
{
    ContractTestingBiteDao dao;
    EXPECT_EQ(dao.registerSetting(daoUser(1), 0, 0, 10), BITEDAO_ERROR_NOT_CONTRACT);
    EXPECT_EQ(dao.registerSetting(BITEDAO_TEST_SELF, 0, 0, 10), BITEDAO_ERROR_NOT_CONTRACT);
    EXPECT_EQ(dao.registerSetting(id(6, 0, 0, 0), 32, 0, 10), BITEDAO_ERROR_INVALID_REGISTRATION);
    EXPECT_EQ(dao.registerSetting(id(6, 0, 0, 0), 31, -5, 10), BITEDAO_OK);

    // Contract 6 registered setting 31 for itself only
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);
    dao.endEpoch();
    EXPECT_EQ(dao.propose(a, 6, 31, -5).returnCode, BITEDAO_OK);
    EXPECT_EQ(dao.propose(a, 7, 31, 1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
}

TEST(ContractBiteDao, RegistryListsAllSettings)
{
    ContractTestingBiteDao dao;
    // 3 own settings + 18 settings of TARGET
    BITEDAO::GetRegisteredSettings_output out = dao.registered();
    EXPECT_EQ(out.count, 21ULL);
    EXPECT_EQ(out.nextIndex, NULL_INDEX);

    bool foundMinStake = false, foundTarget = false;
    for (uint64 i = 0; i < out.count; i++)
    {
        BITEDAO::RegisteredSetting e = out.entries.get(i);
        if (e.contractIndex == BITEDAO_CONTRACT_INDEX && e.settingNumber == BITEDAO_SETTING_MIN_STAKE)
        {
            foundMinStake = true;
            EXPECT_TRUE(e.hasValue);
            EXPECT_EQ(e.value, 15000000);
            EXPECT_EQ(e.lower, 10000000);
            EXPECT_EQ(e.upper, 50000000);
        }
        if (e.contractIndex == TARGET && e.settingNumber == 3)
        {
            foundTarget = true;
            EXPECT_FALSE(e.hasValue);
            EXPECT_EQ(e.lower, 0);
            EXPECT_EQ(e.upper, 1000000);
        }
    }
    EXPECT_TRUE(foundMinStake);
    EXPECT_TRUE(foundTarget);

    // Paging: 81 settings in total need two pages
    for (uint16 s = 0; s < 30; s++)
    {
        EXPECT_EQ(dao.registerSetting(id(6, 0, 0, 0), s, 0, 1), BITEDAO_OK);
        EXPECT_EQ(dao.registerSetting(id(7, 0, 0, 0), s, 0, 1), BITEDAO_OK);
    }
    out = dao.registered();
    EXPECT_EQ(out.count, 64ULL);
    EXPECT_NE(out.nextIndex, NULL_INDEX);
    BITEDAO::GetRegisteredSettings_output out2 = dao.registered(out.nextIndex);
    EXPECT_EQ(out2.count, 17ULL);
    EXPECT_EQ(out2.nextIndex, NULL_INDEX);
}

TEST(ContractBiteDao, RegistrationChangesAffectProposals)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);
    dao.endEpoch(); // stake becomes eligible to vote

    // Same bounds again: no change, still OK
    EXPECT_EQ(dao.registerSetting(id(TARGET, 0, 0, 0), 1, 0, 1000000), BITEDAO_OK);

    // Bounds tightened while the proposal is open: passed vote is not stored
    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 1, 900);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.registerSetting(id(TARGET, 0, 0, 0), 1, 0, 500), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_FALSE(dao.getSetting(TARGET, 1).exists);

    // Removed setting: new proposals are rejected and refunded
    EXPECT_EQ(dao.registerSetting(id(TARGET, 0, 0, 0), 1, 1, 0), BITEDAO_OK);
    sint64 before = getBalance(a);
    EXPECT_EQ(dao.propose(a, TARGET, 1, 1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(getBalance(a), before + 1000000); // helper gives the fee first, it is refunded in full
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
    EXPECT_EQ(dao.registered().count, 20ULL);
}

// Removing a registration removes its decision; removing nothing is an error without log or state change.
TEST(ContractBiteDao, UnregisterRemovesDecision)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    const id target(TARGET, 0, 0, 0);
    dao.giveAndStake(a, 50000000);
    dao.endEpoch();

    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 4, 1);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_TRUE(dao.getSetting(TARGET, 4).exists);

    EXPECT_EQ(dao.registerSetting(target, 4, 1, 0), BITEDAO_OK);
    EXPECT_FALSE(dao.getSetting(TARGET, 4).exists);
    EXPECT_EQ(dao.registerSetting(target, 4, 1, 0), BITEDAO_ERROR_NOT_REGISTERED);
    EXPECT_EQ(dao.registerSetting(target, 25, 1, 0), BITEDAO_ERROR_NOT_REGISTERED);

    // Registered again: no old decision, and a rejected proposal does not bring it back
    EXPECT_EQ(dao.registerSetting(target, 4, 0, 1), BITEDAO_OK);
    EXPECT_FALSE(dao.getSetting(TARGET, 4).exists);
    p = dao.propose(a, TARGET, 4, 1);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_FALSE(dao.getSetting(TARGET, 4).exists);
}

// A decision outside new, narrower bounds is removed, so it does not come back when the bounds widen again.
TEST(ContractBiteDao, DecisionOutsideNewBoundsIsRemoved)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    const id target(TARGET, 0, 0, 0);
    dao.giveAndStake(a, 50000000);
    dao.endEpoch();
    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 4, 900000);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_EQ(dao.getSetting(TARGET, 4).value, 900000);

    // Narrower bounds that still contain the decision keep it
    EXPECT_EQ(dao.registerSetting(target, 4, 0, 950000), BITEDAO_OK);
    EXPECT_TRUE(dao.getSetting(TARGET, 4).exists);
    // Bounds that exclude it remove it, and widening again does not bring it back
    EXPECT_EQ(dao.registerSetting(target, 4, 0, 500000), BITEDAO_OK);
    EXPECT_FALSE(dao.getSetting(TARGET, 4).exists);
    EXPECT_EQ(dao.registerSetting(target, 4, 0, 1000000), BITEDAO_OK);
    EXPECT_FALSE(dao.getSetting(TARGET, 4).exists);
}

// A general proposal asks a yes/no question (in its URL); it changes no setting and its result is kept in the history.
TEST(ContractBiteDao, GeneralProposals)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2);
    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 50000000);
    dao.endEpoch();

    // Setting 0 and value 0 only, and the question must be given
    EXPECT_EQ(dao.propose(a, BITEDAO_GENERAL_PROPOSAL, 1, 0).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(a, BITEDAO_GENERAL_PROPOSAL, 0, 5).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(a, BITEDAO_GENERAL_PROPOSAL, 0, 0, 1000000LL, "").returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);

    // Several general proposals at the same time, same fee as any proposal
    const uint64 burnedBefore = dao.daoInfo().totalBurned;
    BITEDAO::SubmitProposal_output yes = dao.propose(a, BITEDAO_GENERAL_PROPOSAL, 0, 0, 1000000LL, "https://github.com/biteonqubic/proposals/partner.md");
    BITEDAO::SubmitProposal_output no = dao.propose(b, BITEDAO_GENERAL_PROPOSAL, 0, 0, 1000000LL, "https://github.com/biteonqubic/proposals/roadmap.md");
    EXPECT_EQ(yes.returnCode, BITEDAO_OK);
    EXPECT_EQ(no.returnCode, BITEDAO_OK);
    EXPECT_EQ(dao.daoInfo().totalBurned, burnedBefore + 2000000);

    // Same rules as any proposal: one open proposal per member, and the proposer's stake is locked
    EXPECT_EQ(dao.propose(a, BITEDAO_GENERAL_PROPOSAL, 0, 0).returnCode, BITEDAO_ERROR_TOO_MANY_PROPOSALS);
    EXPECT_EQ(dao.propose(a, TARGET, 1, 5).returnCode, BITEDAO_ERROR_TOO_MANY_PROPOSALS);
    EXPECT_EQ(dao.unstake(a, 100000000), 0);
    EXPECT_EQ(dao.daoInfo().totalBurned, burnedBefore + 2000000);

    EXPECT_EQ(dao.vote(a, yes.slot, yes.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(b, yes.slot, yes.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(a, no.slot, no.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();

    BITEDAO::ClosedProposal c;
    ASSERT_TRUE(dao.findClosed(yes.proposalId, c));
    EXPECT_EQ(c.result, BITEDAO_RESULT_PASSED);
    EXPECT_EQ(c.proposal.targetContract, BITEDAO_GENERAL_PROPOSAL);
    EXPECT_EQ(c.yesVotes, 2ULL);
    EXPECT_EQ(c.proposal.url.get(0), (uint8)'h');
    ASSERT_TRUE(dao.findClosed(no.proposalId, c));
    EXPECT_EQ(c.result, BITEDAO_RESULT_REJECTED);
    EXPECT_FALSE(dao.getSetting(BITEDAO_GENERAL_PROPOSAL, 0).exists); // nothing stored as a setting
}

// Results of closed proposals stay readable, the last 64 of them.
TEST(ContractBiteDao, HistoryKeepsResults)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2);
    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 50000000);
    dao.endEpoch();

    BITEDAO::SubmitProposal_output yes = dao.propose(a, TARGET, 1, 11);
    BITEDAO::SubmitProposal_output no = dao.propose(b, TARGET, 2, 22);
    EXPECT_EQ(dao.vote(a, yes.slot, yes.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(b, yes.slot, yes.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(b, no.slot, no.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    dao.endEpoch();
    const uint16 closeEpoch = (uint16)system.epoch;
    dao.endEpoch();

    EXPECT_EQ(dao.history().closedCount, 2ULL);
    BITEDAO::ClosedProposal c;
    ASSERT_TRUE(dao.findClosed(yes.proposalId, c));
    EXPECT_EQ(c.result, BITEDAO_RESULT_PASSED);
    EXPECT_EQ(c.proposal.value, 11);
    EXPECT_EQ(c.proposal.proposer, a);
    EXPECT_EQ(c.voters, 2ULL);
    EXPECT_EQ(c.yesVotes, 2ULL);
    EXPECT_EQ(c.voterStake, 150000000ULL);
    EXPECT_EQ(c.eligibleMembers, 2ULL);
    EXPECT_EQ(c.eligibleStake, 150000000ULL);
    EXPECT_EQ(c.closedEpoch, closeEpoch);
    ASSERT_TRUE(dao.findClosed(no.proposalId, c));
    EXPECT_EQ(c.result, BITEDAO_RESULT_REJECTED);
    EXPECT_EQ(c.noVotes, 1ULL);
    EXPECT_EQ(c.voters, 1ULL);

    // 16 members open 16 proposals per round; after 5 rounds 82 proposals have closed and the last 64 are kept
    for (uint16 m = 0; m < 16; m++)
        dao.giveAndStake(daoUser(300 + m), 20000000);
    dao.endEpoch();
    for (int round = 0; round < 5; round++)
    {
        for (uint16 m = 0; m < 16; m++)
            EXPECT_EQ(dao.propose(daoUser(300 + m), TARGET, m, 1).returnCode, BITEDAO_OK);
        dao.endEpoch();
        dao.endEpoch();
    }
    BITEDAO::GetHistory_output h = dao.history();
    EXPECT_EQ(h.closedCount, 82ULL);
    uint64 minId = ~0ULL, maxId = 0;
    for (uint64 i = 0; i < BITEDAO_HISTORY_SIZE; i++)
    {
        const uint64 pid = h.entries.get(i).proposal.proposalId;
        minId = std::min(minId, pid);
        maxId = std::max(maxId, pid);
        EXPECT_EQ(h.entries.get(i).result, BITEDAO_RESULT_REJECTED); // nobody voted
    }
    EXPECT_EQ(maxId, 82ULL);
    EXPECT_EQ(minId, 19ULL);
}

// ---------------------------------------------------------------- voting

TEST(ContractBiteDao, ProposalPassesAndIsReadableByOtherContracts)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2), c = daoUser(3), d = daoUser(4);
    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 50000000);
    dao.giveAndStake(c, 30000000);
    dao.giveAndStake(d, 25000000);
    dao.endEpoch(); // stake becomes eligible to vote

    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 3, 777);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId + 1, BITEDAO_VOTE_YES), BITEDAO_ERROR_PROPOSAL_NOT_ACTIVE);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, 3), BITEDAO_ERROR_INVALID_VOTE);
    EXPECT_EQ(dao.vote(daoUser(9), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_ERROR_NOT_MEMBER);

    BITEDAO::GetProposal_output info = dao.getProposal(p.slot);
    EXPECT_TRUE(info.active);
    EXPECT_EQ(info.voters, 1ULL);
    EXPECT_EQ(info.voterStake, 100000000ULL);

    EXPECT_FALSE(dao.getSetting(TARGET, 3).exists);
    dao.endEpoch(); // proposal epoch ends, still open
    EXPECT_TRUE(dao.getProposal(p.slot).active);
    dao.endEpoch(); // second epoch ends, counted
    EXPECT_FALSE(dao.getProposal(p.slot).active);

    // 100M of 205M stake (>= 33%), 1 of 4 wallets (>= 25%), 1 yes 0 no
    BITEDAO::GetSetting_output s = dao.getSetting(TARGET, 3);
    EXPECT_TRUE(s.exists);
    EXPECT_EQ(s.value, 777);

    // A newer decision on the same setting overwrites the value
    p = dao.propose(b, TARGET, 3, 888);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_EQ(dao.getSetting(TARGET, 3).value, 888);
}

TEST(ContractBiteDao, ProposalFailsWithoutStakeQuorum)
{
    ContractTestingBiteDao dao;
    dao.giveAndStake(daoUser(1), 100000000);
    dao.giveAndStake(daoUser(2), 50000000);
    dao.giveAndStake(daoUser(3), 25000000);
    dao.endEpoch(); // stake becomes eligible to vote

    // 25M of 175M stake = 14% < 33%
    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(3), TARGET, 1, 1);
    EXPECT_EQ(dao.vote(daoUser(3), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_FALSE(dao.getSetting(TARGET, 1).exists);
}

TEST(ContractBiteDao, ProposalFailsWithoutWalletQuorum)
{
    ContractTestingBiteDao dao;
    dao.giveAndStake(daoUser(1), 100000000);
    for (uint64 i = 2; i <= 5; i++)
    {
        dao.giveAndStake(daoUser(i), 25000000);
    }
    dao.endEpoch(); // stake becomes eligible to vote

    // 100M of 200M stake = 50%, but 1 of 5 wallets = 20% < 25%
    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(1), TARGET, 1, 1);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_FALSE(dao.getSetting(TARGET, 1).exists);
}

TEST(ContractBiteDao, TieAndMajorityByWallets)
{
    ContractTestingBiteDao dao;
    dao.giveAndStake(daoUser(1), 100000000);
    dao.giveAndStake(daoUser(2), 25000000);
    dao.giveAndStake(daoUser(3), 25000000);
    dao.endEpoch(); // stake becomes eligible to vote

    // Tie: rejected
    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(1), TARGET, 1, 1);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(2), p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_FALSE(dao.getSetting(TARGET, 1).exists);

    // One wallet one vote: the big holder is outvoted by two small wallets
    p = dao.propose(daoUser(1), TARGET, 1, 1);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(2), p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(3), p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_FALSE(dao.getSetting(TARGET, 1).exists);

    // Changing a vote counts the latest choice
    p = dao.propose(daoUser(1), TARGET, 1, 1);
    EXPECT_EQ(dao.vote(daoUser(2), p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(2), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_TRUE(dao.getSetting(TARGET, 1).exists);
}

TEST(ContractBiteDao, VoterIsLockedUntilProposalCloses)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2), c = daoUser(3);
    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 50000000);
    dao.giveAndStake(c, 20000000);
    dao.endEpoch(); // stake becomes eligible to vote

    BITEDAO::SubmitProposal_output p = dao.propose(c, TARGET, 1, 1);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_TRUE(dao.getMember(a).locked);
    EXPECT_FALSE(dao.getMember(b).locked);

    EXPECT_EQ(dao.unstake(a, 100000000), 0);
    EXPECT_EQ(dao.unstake(b, 50000000), (sint64)(50000000)); // non-voter can always leave

    dao.endEpoch();
    EXPECT_EQ(dao.unstake(a, 100000000), 0);
    dao.endEpoch();
    EXPECT_FALSE(dao.getMember(a).locked);
    EXPECT_EQ(dao.unstake(a, 100000000), (sint64)(100000000));
    dao.getState()->checkTotalStake();
}

TEST(ContractBiteDao, OwnSettingChangedByDao)
{
    ContractTestingBiteDao dao;
    dao.giveAndStake(daoUser(1), 100000000);
    dao.giveAndStake(daoUser(2), 20000000);
    dao.endEpoch(); // stake becomes eligible to vote

    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(1), BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, 30000000);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    p = dao.propose(daoUser(2), BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_PROPOSAL_FEE, 2000000);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_EQ(dao.getState()->getMinStake(), 30000000);
    EXPECT_EQ(dao.getState()->getProposalFee(), 2000000);
    EXPECT_EQ(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE).value, 30000000);
    EXPECT_EQ(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_PROPOSAL_FEE).value, 2000000);

    const id b = daoUser(3);
    EXPECT_EQ(dao.qxTransfer(dao.issuer, 29000000, b), 29000000);
    EXPECT_LE(dao.stake(b, 29000000), 0);
}

TEST(ContractBiteDao, VoteFeeIsBurnedAndChangeable)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 100000000);
    dao.endEpoch();
    BITEDAO::SubmitProposal_output p = dao.propose(a, BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_VOTE_FEE, 50000);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);

    // Too little: refunded, no vote recorded
    sint64 before = getBalance(a);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES, 9999), BITEDAO_ERROR_INSUFFICIENT_FEE);
    EXPECT_EQ(getBalance(a), before + 9999 + 1); // helper adds fee + 1, the fee is refunded
    EXPECT_EQ(dao.getProposal(p.slot).voters, 0ULL);

    // Error after the fee check: refunded as well
    before = getBalance(a);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, 3, 10000), BITEDAO_ERROR_INVALID_VOTE);
    EXPECT_EQ(getBalance(a), before + 10001);

    // Exact fee and overpaid fee: fee burned, excess refunded
    const uint64 burnedBefore = dao.daoInfo().totalBurned;
    before = getBalance(a);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES, 10500), BITEDAO_OK);
    EXPECT_EQ(getBalance(a), before + 1 + 500);
    EXPECT_EQ(dao.daoInfo().totalBurned, burnedBefore + 10000);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);

    // The DAO raises the vote fee to 50,000
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_EQ(dao.daoInfo().voteFee, 50000);
    p = dao.propose(a, TARGET, 1, 1);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES, 10000), BITEDAO_ERROR_INSUFFICIENT_FEE);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES, 50000), BITEDAO_OK);

    // Outside the bounds 1,000 - 100,000: rejected at submission
    EXPECT_EQ(dao.propose(a, BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_VOTE_FEE, 999).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(a, BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_VOTE_FEE, 100001).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);

    // Changing the vote is a new vote and costs the fee again
    const uint64 burnedBeforeChange = dao.daoInfo().totalBurned;
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_NO, 50000), BITEDAO_OK);
    EXPECT_EQ(dao.daoInfo().totalBurned, burnedBeforeChange + 50000);
    EXPECT_EQ(dao.getProposal(p.slot).noVotes, 1ULL);
    EXPECT_EQ(dao.getProposal(p.slot).yesVotes, 0ULL);
}

TEST(ContractBiteDao, NewStakeCannotVoteOrCountInQuorum)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2), c = daoUser(3);
    dao.giveAndStake(a, 100000000);
    dao.endEpoch();

    // b joins in the proposal epoch: cannot vote now, can vote in the next epoch
    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 1, 5);
    dao.giveAndStake(b, 20000000);
    EXPECT_EQ(dao.vote(b, p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_ERROR_NOT_ELIGIBLE);
    EXPECT_EQ(dao.vote(a, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.getProposal(p.slot).eligibleMembers, 1ULL);
    EXPECT_EQ(dao.getProposal(p.slot).eligibleStake, 100000000ULL);
    dao.endEpoch();
    EXPECT_EQ(dao.getProposal(p.slot).eligibleMembers, 2ULL);

    // c joins in the last epoch with a big stake: it neither votes nor raises the quorum base
    dao.giveAndStake(c, 1000000000);
    EXPECT_EQ(dao.vote(c, p.slot, p.proposalId, BITEDAO_VOTE_NO), BITEDAO_ERROR_NOT_ELIGIBLE);
    BITEDAO::GetProposal_output info = dao.getProposal(p.slot);
    EXPECT_EQ(info.eligibleMembers, 2ULL);
    EXPECT_EQ(info.eligibleStake, 120000000ULL);
    EXPECT_EQ(info.voterStake, 100000000ULL);
    dao.endEpoch();
    EXPECT_EQ(dao.getSetting(TARGET, 1).value, 5); // 100M of 120M, 1 of 2 wallets, 1 yes

    // A top-up in the current epoch does not add voting weight
    dao.giveAndStake(b, 500000000);
    p = dao.propose(a, TARGET, 2, 7);
    EXPECT_EQ(dao.vote(b, p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.getProposal(p.slot).voterStake, 20000000ULL);
}

TEST(ContractBiteDao, ProposalUrlIsStored)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1);
    dao.giveAndStake(a, 50000000);
    dao.endEpoch();
    const char* url = "https://github.com/biteonqubic/proposals/blob/main/lock-fee.md";
    BITEDAO::SubmitProposal_output p = dao.propose(a, TARGET, 1, 5, 10000000LL, url);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);

    BITEDAO::GetProposal_output one = dao.getProposal(p.slot);
    BITEDAO::ProposalView v = dao.getProposals().proposals.get(p.slot);
    uint64 len = strlen(url);
    for (uint64 i = 0; i < 256; i++)
    {
        uint8 expected = (i < len) ? (uint8)url[i] : 0;
        EXPECT_EQ(one.proposal.url.get(i), expected);
        EXPECT_EQ(v.proposal.url.get(i), expected);
    }
}

TEST(ContractBiteDao, GetProposalsListsAllSlots)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2);
    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 50000000);
    dao.endEpoch();

    BITEDAO::SubmitProposal_output p1 = dao.propose(a, TARGET, 1, 11);
    BITEDAO::SubmitProposal_output p2 = dao.propose(b, TARGET, 2, 22);
    EXPECT_EQ(dao.vote(a, p1.slot, p1.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    EXPECT_EQ(dao.vote(b, p1.slot, p1.proposalId, BITEDAO_VOTE_NO), BITEDAO_OK);
    EXPECT_EQ(dao.vote(b, p2.slot, p2.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);

    BITEDAO::GetProposals_output all = dao.getProposals();
    EXPECT_EQ(all.eligibleMembers, 2ULL);
    EXPECT_EQ(all.eligibleStake, 150000000ULL);
    int active = 0;
    for (uint64 i = 0; i < BITEDAO_MAX_PROPOSALS; i++)
    {
        BITEDAO::ProposalView v = all.proposals.get(i);
        BITEDAO::GetProposal_output one = dao.getProposal(i);
        EXPECT_EQ(v.active, one.active);
        EXPECT_EQ(v.proposal.proposalId, one.proposal.proposalId);
        EXPECT_EQ(v.voters, one.voters);
        EXPECT_EQ(v.voterStake, one.voterStake);
        EXPECT_EQ(v.yesVotes, one.yesVotes);
        EXPECT_EQ(v.noVotes, one.noVotes);
        if (v.active)
            active++;
    }
    EXPECT_EQ(active, 2);
    BITEDAO::ProposalView v1 = all.proposals.get(p1.slot);
    EXPECT_EQ(v1.proposal.value, 11);
    EXPECT_EQ(v1.yesVotes, 1ULL);
    EXPECT_EQ(v1.noVotes, 1ULL);
    EXPECT_EQ(v1.voterStake, 150000000ULL);
}

// Full capacity: 1000 members at the absolute minimum stake hold the whole BITE supply,
// all 32 proposal slots are open and voted on by everybody,
// then revenue is distributed.
TEST(ContractBiteDao, FullCapacity)
{
    ContractTestingBiteDao dao;
    const uint64 N = 1000;
    const uint64 MIN = 10000000ULL;

    // Lower the minimum stake to 10M through a DAO proposal
    dao.giveAndStake(daoUser(0), 2 * MIN);
    dao.endEpoch();
    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(0), BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, (sint64)MIN);
    EXPECT_EQ(dao.vote(daoUser(0), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.endEpoch();
    EXPECT_EQ(dao.getState()->getMinStake(), (sint64)MIN);
    EXPECT_EQ(dao.unstake(daoUser(0), MIN), (sint64)(MIN));
    EXPECT_EQ(dao.qxTransfer(daoUser(0), (sint64)MIN, dao.issuer), (sint64)MIN); // back to the issuer

    for (uint64 i = 1; i < N; i++)
    {
        dao.giveAndStake(daoUser(i), MIN);
    }
    EXPECT_EQ(dao.getState()->memberCount(), N);
    EXPECT_EQ(dao.getState()->getTotalStake(), BITE_SUPPLY);
    EXPECT_EQ(dao.sharesUnder(dao.issuer, QX_CONTRACT_INDEX), 0);
    dao.getState()->checkTotalStake();
    dao.endEpoch();

    // 32 proposals, every member votes on every one: even ones yes, odd ones no
    const uint16 P = (uint16)BITEDAO_MAX_PROPOSALS;
    BITEDAO::SubmitProposal_output props[BITEDAO_MAX_PROPOSALS];
    uint16 propContract[BITEDAO_MAX_PROPOSALS], propSetting[BITEDAO_MAX_PROPOSALS];
    for (uint16 s = 18; s < P; s++)
        EXPECT_EQ(dao.registerSetting(id(TARGET, 0, 0, 0), s, 0, 1000000), BITEDAO_OK);
    for (uint16 s = 0; s < P; s++)
    {
        propContract[s] = TARGET;
        propSetting[s] = s;
        props[s] = dao.propose(daoUser(s), TARGET, s, 100 + s);
        EXPECT_EQ(props[s].returnCode, BITEDAO_OK);
    }
    EXPECT_EQ(dao.propose(daoUser(32), 6, 0, 1).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL); // not registered
    EXPECT_EQ(dao.registerSetting(id(6, 0, 0, 0), 0, 0, 10), BITEDAO_OK);
    EXPECT_EQ(dao.propose(daoUser(32), 6, 0, 1).returnCode, BITEDAO_ERROR_NO_PROPOSAL_SLOT);
    for (uint64 i = 0; i < N; i++)
    {
        for (uint16 s = 0; s < P; s++)
        {
            EXPECT_EQ(dao.vote(daoUser(i), props[s].slot, props[s].proposalId, (s & 1) ? BITEDAO_VOTE_NO : BITEDAO_VOTE_YES), BITEDAO_OK);
        }
    }
    BITEDAO::GetProposals_output all = dao.getProposals();
    EXPECT_EQ(all.eligibleMembers, N);
    for (uint64 i = 0; i < BITEDAO_MAX_PROPOSALS; i++)
    {
        EXPECT_EQ(all.proposals.get(i).voters, N);
        EXPECT_EQ(all.proposals.get(i).voterStake, BITE_SUPPLY);
    }
    EXPECT_TRUE(dao.getMember(daoUser(5)).locked);
    EXPECT_EQ(dao.unstake(daoUser(0), MIN), 0); // own proposal in slot 0, checked first
    EXPECT_EQ(dao.unstake(daoUser(500), MIN), 0);

    // Revenue arrives in the closing epoch
    const sint64 revenue = 1000000000LL;
    increaseEnergy(BITEDAO_TEST_SELF, revenue);
    const sint64 before = getBalance(daoUser(777));
    dao.endEpoch();
    dao.endEpoch();

    for (uint16 s = 0; s < P; s++)
    {
        BITEDAO::GetSetting_output r = dao.getSetting(propContract[s], propSetting[s]);
        EXPECT_EQ(r.exists, (s & 1) == 0);
        if (r.exists)
            EXPECT_EQ(r.value, 100 + s);
    }
    EXPECT_EQ(dao.getProposals().proposals.get(0).active, false);
    EXPECT_FALSE(dao.getMember(daoUser(5)).locked);
    EXPECT_EQ(dao.history().closedCount, 33ULL); // the minimum stake proposal and the 32 above

    // 70% of 1e9 split over 1000 equal stakes = 700,000 each, nothing left in the contract
    EXPECT_EQ(getBalance(daoUser(777)) - before, 700000);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);

    // Everybody can leave again
    for (uint64 i = 0; i < N; i++)
    {
        EXPECT_EQ(dao.unstake(daoUser(i), MIN), (sint64)(MIN));
    }
    EXPECT_EQ(dao.getState()->memberCount(), 0ULL);
    EXPECT_EQ(dao.getState()->getTotalStake(), 0ULL);
    EXPECT_EQ(dao.sharesUnder(daoUser(42), QX_CONTRACT_INDEX), (sint64)MIN);
    dao.endEpoch();
}

// ---------------------------------------------------------------- revenue

TEST(ContractBiteDao, RevenueDistribution)
{
    ContractTestingBiteDao dao;
    const id a = daoUser(1), b = daoUser(2), c = daoUser(3), shareholder = daoUser(50);

    // All 676 BITEDAO shares belong to one shareholder
    int issuanceIndex, ownershipIndex, possessionIndex, dstOwnershipIndex, dstPossessionIndex;
    issueAsset(NULL_ID, "BITEDAO", 0, "0000000", NUMBER_OF_COMPUTORS, QX_CONTRACT_INDEX, &issuanceIndex, &ownershipIndex, &possessionIndex);
    transferShareOwnershipAndPossession(ownershipIndex, possessionIndex, shareholder, NUMBER_OF_COMPUTORS, &dstOwnershipIndex, &dstPossessionIndex, true);
    increaseEnergy(shareholder, 1);

    dao.giveAndStake(a, 100000000);
    dao.giveAndStake(b, 50000000);
    dao.endEpoch(); // no revenue yet, stake of a and b becomes eligible
    EXPECT_EQ(dao.getMember(a).pending, 0ULL);

    dao.giveAndStake(c, 30000000); // pending in this epoch, gets nothing yet
    EXPECT_EQ(dao.getMember(c).pending, 30000000ULL);

    increaseEnergy(BITEDAO_TEST_SELF, 1000000);
    const sint64 aBefore = getBalance(a), bBefore = getBalance(b), cBefore = getBalance(c), shBefore = getBalance(shareholder);

    dao.endEpoch();

    // 70% = 700,000 by eligible stake 100M : 50M
    EXPECT_EQ(getBalance(a) - aBefore, 466666);
    EXPECT_EQ(getBalance(b) - bBefore, 233333);
    EXPECT_EQ(getBalance(c) - cBefore, 0);
    // 15% = 150,000, 221 per share for 676 shares
    EXPECT_EQ(getBalance(shareholder) - shBefore, 221 * 676);
    // everything else burned, nothing carried over
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
    EXPECT_EQ(dao.getMember(c).pending, 0ULL);

    // Next epoch c is eligible too
    increaseEnergy(BITEDAO_TEST_SELF, 1800000);
    const sint64 cBefore2 = getBalance(c);
    dao.endEpoch();
    EXPECT_EQ(getBalance(c) - cBefore2, 210000); // 1,260,000 * 30M / 180M
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
}

// BITEDAO shares sent to BITEDAO itself: their dividend comes back and is burned, and is counted only once.
TEST(ContractBiteDao, OwnSharesHeldByBiteDao)
{
    ContractTestingBiteDao dao;
    const id shareholder = daoUser(50);
    int issuanceIndex, ownershipIndex, possessionIndex, dstOwnershipIndex, dstPossessionIndex;
    issueAsset(NULL_ID, "BITEDAO", 0, "0000000", NUMBER_OF_COMPUTORS, QX_CONTRACT_INDEX, &issuanceIndex, &ownershipIndex, &possessionIndex);
    transferShareOwnershipAndPossession(ownershipIndex, possessionIndex, shareholder, NUMBER_OF_COMPUTORS - 10, &dstOwnershipIndex, &dstPossessionIndex, true);
    transferShareOwnershipAndPossession(ownershipIndex, possessionIndex, BITEDAO_TEST_SELF, 10, &dstOwnershipIndex, &dstPossessionIndex, true);
    increaseEnergy(shareholder, 1);

    const BITEDAO::GetInfo_output before = dao.daoInfo();
    increaseEnergy(BITEDAO_TEST_SELF, 1000000);
    const sint64 shBefore = getBalance(shareholder);
    dao.endEpoch();

    // 221 per share; only the 666 outside shares leave the contract
    EXPECT_EQ(getBalance(shareholder) - shBefore, 221 * 666);
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
    const BITEDAO::GetInfo_output after = dao.daoInfo();
    EXPECT_EQ(after.totalDistributedToShareholders - before.totalDistributedToShareholders, 221ULL * 666);
    EXPECT_EQ(after.totalBurned - before.totalBurned, 1000000ULL - 221 * 666);
}

TEST(ContractBiteDao, RevenueWithoutMembersIsBurned)
{
    ContractTestingBiteDao dao;
    increaseEnergy(BITEDAO_TEST_SELF, 1000000);
    dao.endEpoch();
    EXPECT_EQ(getBalance(BITEDAO_TEST_SELF), 0);
}

// ---------------------------------------------------------------- shareholder voting

static const id SH1 = daoUser(201);
static const id SH2 = daoUser(202);
static const id SH3 = daoUser(203);

class ContractTestingBiteDaoShareholders : public ContractTestingBiteDao
{
public:
    ContractTestingBiteDaoShareholders()
    {
        // 400 + 200 + 76 = 676 shares
        std::vector<std::pair<m256i, unsigned int>> shares{ { SH1, 400 }, { SH2, 200 }, { SH3, 76 } };
        issueContractShares(BITEDAO_CONTRACT_INDEX, shares);
        increaseEnergy(SH1, 1000);
        increaseEnergy(SH2, 1000);
        increaseEnergy(SH3, 1000);
        increaseEnergy(daoUser(9), 1000);
    }

    uint16 shPropose(const id& who, uint64 variable, sint64 value)
    {
        BITEDAO::ProposalDataT input; // = SetShareholderProposal_input
        setMemory(input, 0);
        input.epoch = system.epoch;
        input.type = ProposalTypes::VariableYesNo;
        input.data.variableOptions.variable = variable;
        input.data.variableOptions.value = value;
        uint16 output; // = SetShareholderProposal_output
        increaseEnergy(who, BITEDAO_SHAREHOLDER_PROPOSAL_FEE);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 65534, input, output, who, BITEDAO_SHAREHOLDER_PROPOSAL_FEE);
        return output;
    }

    bool shVote(const id& who, uint16 proposalIndex, sint64 voteValue)
    {
        BITEDAO::GetShareholderProposal_input pin{ proposalIndex };
        BITEDAO::GetShareholderProposal_output pout;
        callFunction(BITEDAO_CONTRACT_INDEX, 65533, pin, pout);
        // Contract procedure expects ProposalMultiVoteDataV1, ProposalSingleVoteDataV1 is compatible
        ProposalSingleVoteDataV1 input{ proposalIndex, pout.proposal.type, pout.proposal.tick, voteValue };
        BITEDAO::SetShareholderVotes_output output;
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 65535, input, output, who, 0, false);
        return output;
    }

    BITEDAO::GetInfo_output info()
    {
        BITEDAO::GetInfo_input input;
        BITEDAO::GetInfo_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 2, input, output);
        return output;
    }

    // Proposal by SH1, all shareholders vote yes, epoch ends.
    void passShareholderProposal(uint64 variable, sint64 value)
    {
        uint16 idx = shPropose(SH1, variable, value);
        EXPECT_NE((int)idx, (int)INVALID_PROPOSAL_INDEX);
        EXPECT_TRUE(shVote(SH1, idx, 1));
        EXPECT_TRUE(shVote(SH2, idx, 1));
        EXPECT_TRUE(shVote(SH3, idx, 1));
        endEpoch();
    }
};

TEST(ContractBiteDao, ShareholderProposalRequiresShares)
{
    ContractTestingBiteDaoShareholders dao;
    EXPECT_EQ((int)dao.shPropose(daoUser(9), BITEDAO_SH_VAR_STAKE_QUORUM, 50), (int)INVALID_PROPOSAL_INDEX);
    EXPECT_EQ((int)dao.shPropose(SH1, BITEDAO_SH_VAR_COUNT, 50), (int)INVALID_PROPOSAL_INDEX); // unknown variable
    EXPECT_NE((int)dao.shPropose(SH1, BITEDAO_SH_VAR_STAKE_QUORUM, 50), (int)INVALID_PROPOSAL_INDEX);
}

TEST(ContractBiteDao, ShareholdersChangeQuorums)
{
    ContractTestingBiteDaoShareholders dao;
    EXPECT_EQ(dao.info().stakeQuorumPercent, 33);
    EXPECT_EQ(dao.info().walletQuorumPercent, 25);

    dao.passShareholderProposal(BITEDAO_SH_VAR_STAKE_QUORUM, 50);
    EXPECT_EQ(dao.info().stakeQuorumPercent, 50);

    dao.passShareholderProposal(BITEDAO_SH_VAR_WALLET_QUORUM, 10);
    EXPECT_EQ(dao.info().walletQuorumPercent, 10);

    // Outside 10..67 is ignored even if accepted by vote
    dao.passShareholderProposal(BITEDAO_SH_VAR_STAKE_QUORUM, 80);
    EXPECT_EQ(dao.info().stakeQuorumPercent, 50);
    dao.passShareholderProposal(BITEDAO_SH_VAR_WALLET_QUORUM, 5);
    EXPECT_EQ(dao.info().walletQuorumPercent, 10);
}

TEST(ContractBiteDao, ShareholderProposalWithoutQuorumDoesNothing)
{
    ContractTestingBiteDaoShareholders dao;
    // 400 of 676 votes is below the Qubic shareholder quorum of 451
    uint16 idx = dao.shPropose(SH1, BITEDAO_SH_VAR_STAKE_QUORUM, 50);
    EXPECT_TRUE(dao.shVote(SH1, idx, 1));
    dao.endEpoch();
    EXPECT_EQ(dao.info().stakeQuorumPercent, 33);

    // Majority votes no
    idx = dao.shPropose(SH1, BITEDAO_SH_VAR_STAKE_QUORUM, 50);
    EXPECT_TRUE(dao.shVote(SH1, idx, 0));
    EXPECT_TRUE(dao.shVote(SH2, idx, 1));
    EXPECT_TRUE(dao.shVote(SH3, idx, 1));
    dao.endEpoch();
    EXPECT_EQ(dao.info().stakeQuorumPercent, 33);
}

TEST(ContractBiteDao, ShareholdersChangeBoundsAndValuesFollow)
{
    ContractTestingBiteDaoShareholders dao;
    EXPECT_EQ(dao.info().minStake, 15000000);
    EXPECT_EQ(dao.info().minStakeUpper, 50000000);
    EXPECT_EQ(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE).value, 15000000);
    EXPECT_TRUE(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE).exists);

    // Raising the lower bound above the current value moves the value up
    dao.passShareholderProposal(BITEDAO_SH_VAR_MIN_STAKE_LOWER, 30000000);
    EXPECT_EQ(dao.info().minStakeLower, 30000000);
    EXPECT_EQ(dao.info().minStake, 30000000);
    EXPECT_EQ(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE).value, 30000000);

    // Absolute limits 10M - 50M can never be passed
    dao.passShareholderProposal(BITEDAO_SH_VAR_MIN_STAKE_LOWER, 9999999);
    EXPECT_EQ(dao.info().minStakeLower, 30000000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_MIN_STAKE_UPPER, 50000001);
    EXPECT_EQ(dao.info().minStakeUpper, 50000000);

    // An upper bound below the lower bound pulls the lower bound down with it
    dao.passShareholderProposal(BITEDAO_SH_VAR_MIN_STAKE_UPPER, 25000000);
    EXPECT_EQ(dao.info().minStakeUpper, 25000000);
    EXPECT_EQ(dao.info().minStakeLower, 25000000);
    EXPECT_EQ(dao.info().minStake, 25000000);

    // Two decisions of the same epoch give the same result in any order: up to 40M - 45M ...
    uint16 i1 = dao.shPropose(SH1, BITEDAO_SH_VAR_MIN_STAKE_LOWER, 40000000);
    uint16 i2 = dao.shPropose(SH2, BITEDAO_SH_VAR_MIN_STAKE_UPPER, 45000000);
    for (const id& sh : { SH1, SH2, SH3 })
    {
        EXPECT_TRUE(dao.shVote(sh, i1, 1));
        EXPECT_TRUE(dao.shVote(sh, i2, 1));
    }
    dao.endEpoch();
    EXPECT_EQ(dao.info().minStakeLower, 40000000);
    EXPECT_EQ(dao.info().minStakeUpper, 45000000);
    EXPECT_EQ(dao.info().minStake, 40000000);
    // ... and back down to 10M - 20M, upper first this time
    i1 = dao.shPropose(SH1, BITEDAO_SH_VAR_MIN_STAKE_UPPER, 20000000);
    i2 = dao.shPropose(SH2, BITEDAO_SH_VAR_MIN_STAKE_LOWER, 10000000);
    for (const id& sh : { SH1, SH2, SH3 })
    {
        EXPECT_TRUE(dao.shVote(sh, i1, 1));
        EXPECT_TRUE(dao.shVote(sh, i2, 1));
    }
    dao.endEpoch();
    EXPECT_EQ(dao.info().minStakeLower, 10000000);
    EXPECT_EQ(dao.info().minStakeUpper, 20000000);
    EXPECT_EQ(dao.info().minStake, 20000000);

    // Proposal fee: lowering the upper bound moves the fee down; a higher lower bound pushes the upper bound up
    dao.passShareholderProposal(BITEDAO_SH_VAR_PROPOSAL_FEE_UPPER, 500000);
    EXPECT_EQ(dao.info().proposalFeeUpper, 500000);
    EXPECT_EQ(dao.info().proposalFee, 500000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_PROPOSAL_FEE_LOWER, 0);
    EXPECT_EQ(dao.info().proposalFeeLower, 100000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_PROPOSAL_FEE_LOWER, 600000);
    EXPECT_EQ(dao.info().proposalFeeLower, 600000);
    EXPECT_EQ(dao.info().proposalFeeUpper, 600000);
    EXPECT_EQ(dao.info().proposalFee, 600000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_PROPOSAL_FEE_UPPER, 100000001);
    EXPECT_EQ(dao.info().proposalFeeUpper, 600000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_PROPOSAL_FEE_UPPER, 100000000);
    EXPECT_EQ(dao.info().proposalFeeUpper, 100000000);

    // Vote fee: absolute limits 1 - 100,000
    dao.passShareholderProposal(BITEDAO_SH_VAR_VOTE_FEE_UPPER, 5000);
    EXPECT_EQ(dao.info().voteFeeUpper, 5000);
    EXPECT_EQ(dao.info().voteFee, 5000);
    EXPECT_EQ(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_VOTE_FEE).value, 5000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_VOTE_FEE_LOWER, 0);
    EXPECT_EQ(dao.info().voteFeeLower, 1000);
    dao.passShareholderProposal(BITEDAO_SH_VAR_VOTE_FEE_LOWER, 1);
    EXPECT_EQ(dao.info().voteFeeLower, 1);
    dao.passShareholderProposal(BITEDAO_SH_VAR_VOTE_FEE_UPPER, 100001);
    EXPECT_EQ(dao.info().voteFeeUpper, 5000);

    // A DAO proposal outside the new bounds is rejected
    dao.giveAndStake(daoUser(1), 50000000);
    dao.endEpoch();
    EXPECT_EQ(dao.propose(daoUser(1), BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, 25000000, 5000000).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);
    EXPECT_EQ(dao.propose(daoUser(1), BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, 15000000, 5000000).returnCode, BITEDAO_OK);

    // The registry shows the new bounds of the own settings
    BITEDAO::GetRegisteredSettings_output out = dao.registered();
    int checked = 0;
    for (uint64 i = 0; i < out.count; i++)
    {
        BITEDAO::RegisteredSetting e = out.entries.get(i);
        if (e.contractIndex != BITEDAO_CONTRACT_INDEX)
            continue;
        if (e.settingNumber == BITEDAO_SETTING_MIN_STAKE)
        {
            EXPECT_EQ(e.lower, 10000000);
            EXPECT_EQ(e.upper, 20000000);
            EXPECT_EQ(e.value, 20000000);
            checked++;
        }
        if (e.settingNumber == BITEDAO_SETTING_PROPOSAL_FEE)
        {
            EXPECT_EQ(e.lower, 600000);
            EXPECT_EQ(e.upper, 100000000);
            EXPECT_EQ(e.value, 600000);
            checked++;
        }
    }
    EXPECT_EQ(checked, 2);
}

// DAO proposals are counted with the quorum of their voting period; a shareholder change of the same epoch applies afterwards.
TEST(ContractBiteDao, DaoCountBeforeShareholderDecisions)
{
    ContractTestingBiteDaoShareholders dao;
    dao.giveAndStake(daoUser(1), 40000000);
    dao.giveAndStake(daoUser(2), 60000000);
    dao.endEpoch();

    // 40M of 100M stake = 40%: passes with the stake quorum 33%, would fail with 50%
    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(1), TARGET, 1, 9);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.passShareholderProposal(BITEDAO_SH_VAR_STAKE_QUORUM, 50); // in the closing epoch of the DAO proposal
    EXPECT_EQ(dao.info().stakeQuorumPercent, 50);
    EXPECT_TRUE(dao.getSetting(TARGET, 1).exists);
    EXPECT_EQ(dao.getSetting(TARGET, 1).value, 9);
}

// A DAO decision on an own setting and a narrower shareholder bound in the same epoch end: the bound wins.
TEST(ContractBiteDao, DaoDecisionAndNarrowerBoundInSameEpoch)
{
    ContractTestingBiteDaoShareholders dao;
    dao.giveAndStake(daoUser(1), 100000000);
    dao.giveAndStake(daoUser(2), 60000000);
    dao.endEpoch();

    BITEDAO::SubmitProposal_output p = dao.propose(daoUser(1), BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE, 40000000);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(dao.vote(daoUser(1), p.slot, p.proposalId, BITEDAO_VOTE_YES), BITEDAO_OK);
    dao.endEpoch();
    dao.passShareholderProposal(BITEDAO_SH_VAR_MIN_STAKE_UPPER, 25000000); // in the closing epoch of the DAO proposal
    EXPECT_EQ(dao.info().minStakeUpper, 25000000);
    EXPECT_EQ(dao.info().minStake, 25000000);
    EXPECT_EQ(dao.getState()->getMinStake(), 25000000);
    EXPECT_EQ(dao.getSetting(BITEDAO_CONTRACT_INDEX, BITEDAO_SETTING_MIN_STAKE).value, 25000000);

    BITEDAO::GetRegisteredSettings_output out = dao.registered();
    int checked = 0;
    for (uint64 i = 0; i < out.count; i++)
    {
        BITEDAO::RegisteredSetting e = out.entries.get(i);
        if (e.contractIndex == BITEDAO_CONTRACT_INDEX && e.settingNumber == BITEDAO_SETTING_MIN_STAKE)
        {
            EXPECT_EQ(e.upper, 25000000);
            EXPECT_EQ(e.value, 25000000);
            checked++;
        }
    }
    EXPECT_EQ(checked, 1);
}

// ---------------------------------------------------------------- transaction and function formats
// Pins the byte layout documented for wallets, sites and qubic-cli. A change here must update the documentation.

TEST(ContractBiteDao, InterfaceLayout)
{
    // QX TransferShareManagementRights (QX procedure 9), used to stake
    EXPECT_EQ(sizeof(QX::TransferShareManagementRights_input), 56);
    EXPECT_EQ(offsetof(QX::TransferShareManagementRights_input, numberOfShares), 40);
    EXPECT_EQ(offsetof(QX::TransferShareManagementRights_input, newManagingContractIndex), 48);

    // Procedures
    EXPECT_EQ(sizeof(BITEDAO::TransferShareManagementRights_input), sizeof(QX::TransferShareManagementRights_input)); // same layout as QX
    EXPECT_EQ(offsetof(BITEDAO::TransferShareManagementRights_input, numberOfShares), 40);
    EXPECT_EQ(offsetof(BITEDAO::TransferShareManagementRights_input, newManagingContractIndex), 48);
    EXPECT_EQ(sizeof(BITEDAO::TransferShareManagementRights_output), sizeof(QX::TransferShareManagementRights_output));
    EXPECT_EQ(sizeof(BITEDAO::SubmitProposal_input), 272);
    EXPECT_EQ(offsetof(BITEDAO::SubmitProposal_input, value), 0);
    EXPECT_EQ(offsetof(BITEDAO::SubmitProposal_input, targetContract), 8);
    EXPECT_EQ(offsetof(BITEDAO::SubmitProposal_input, settingNumber), 10);
    EXPECT_EQ(offsetof(BITEDAO::SubmitProposal_input, url), 12);
    EXPECT_EQ(sizeof(BITEDAO::SubmitProposal_output), 24);
    EXPECT_EQ(offsetof(BITEDAO::SubmitProposal_output, slot), 8);
    EXPECT_EQ(offsetof(BITEDAO::SubmitProposal_output, returnCode), 16);
    EXPECT_EQ(sizeof(BITEDAO::Vote_input), 24);
    EXPECT_EQ(offsetof(BITEDAO::Vote_input, proposalId), 8);
    EXPECT_EQ(offsetof(BITEDAO::Vote_input, choice), 16);
    EXPECT_EQ(sizeof(BITEDAO::RegisterSetting_input), 24);
    EXPECT_EQ(offsetof(BITEDAO::RegisterSetting_input, upper), 8);
    EXPECT_EQ(offsetof(BITEDAO::RegisterSetting_input, settingNumber), 16);

    // Functions
    EXPECT_EQ(sizeof(BITEDAO::GetSetting_input), 4);
    EXPECT_EQ(offsetof(BITEDAO::GetSetting_input, settingNumber), 2);
    EXPECT_EQ(sizeof(BITEDAO::GetSetting_output), 16);
    EXPECT_EQ(offsetof(BITEDAO::GetSetting_output, exists), 8);
    EXPECT_EQ(sizeof(BITEDAO::GetInfo_output), 136);
    EXPECT_EQ(offsetof(BITEDAO::GetInfo_output, totalBurned), 104);
    EXPECT_EQ(offsetof(BITEDAO::GetInfo_output, voteFee), 112);
    EXPECT_EQ(offsetof(BITEDAO::GetInfo_output, voteFeeUpper), 128);
    EXPECT_EQ(sizeof(BITEDAO::GetMember_input), 32);
    EXPECT_EQ(sizeof(BITEDAO::GetMember_output), 312);
    EXPECT_EQ(offsetof(BITEDAO::GetMember_output, votedProposalId), 16);
    EXPECT_EQ(offsetof(BITEDAO::GetMember_output, voteChoice), 272);
    EXPECT_EQ(offsetof(BITEDAO::GetMember_output, isMember), 304);
    EXPECT_EQ(offsetof(BITEDAO::GetMember_output, locked), 305);
    EXPECT_EQ(sizeof(BITEDAO::DaoProposal), 312);
    EXPECT_EQ(offsetof(BITEDAO::DaoProposal, proposalId), 32);
    EXPECT_EQ(offsetof(BITEDAO::DaoProposal, value), 40);
    EXPECT_EQ(offsetof(BITEDAO::DaoProposal, targetContract), 48);
    EXPECT_EQ(offsetof(BITEDAO::DaoProposal, settingNumber), 50);
    EXPECT_EQ(offsetof(BITEDAO::DaoProposal, startEpoch), 52);
    EXPECT_EQ(offsetof(BITEDAO::DaoProposal, url), 54);
    EXPECT_EQ(sizeof(BITEDAO::GetProposal_input), 8);
    EXPECT_EQ(sizeof(BITEDAO::GetProposal_output), 368);
    EXPECT_EQ(offsetof(BITEDAO::GetProposal_output, voters), 312);
    EXPECT_EQ(offsetof(BITEDAO::GetProposal_output, eligibleStake), 352);
    EXPECT_EQ(offsetof(BITEDAO::GetProposal_output, active), 360);
    EXPECT_EQ(sizeof(BITEDAO::RegisteredSetting), 32);
    EXPECT_EQ(offsetof(BITEDAO::RegisteredSetting, contractIndex), 24);
    EXPECT_EQ(offsetof(BITEDAO::RegisteredSetting, settingNumber), 26);
    EXPECT_EQ(offsetof(BITEDAO::RegisteredSetting, hasValue), 28);
    EXPECT_EQ(sizeof(BITEDAO::GetRegisteredSettings_input), 8);
    EXPECT_EQ(sizeof(BITEDAO::GetRegisteredSettings_output), 2064);
    EXPECT_EQ(offsetof(BITEDAO::GetRegisteredSettings_output, count), 2048);
    EXPECT_EQ(offsetof(BITEDAO::GetRegisteredSettings_output, nextIndex), 2056);
    EXPECT_EQ(sizeof(BITEDAO::ProposalView), 352);
    EXPECT_EQ(offsetof(BITEDAO::ProposalView, voters), 312);
    EXPECT_EQ(offsetof(BITEDAO::ProposalView, active), 344);
    EXPECT_EQ(sizeof(BITEDAO::GetProposals_output), 11280);
    EXPECT_EQ(offsetof(BITEDAO::GetProposals_output, eligibleMembers), 11264);
    EXPECT_EQ(offsetof(BITEDAO::GetProposals_output, eligibleStake), 11272);
    EXPECT_EQ(sizeof(BITEDAO::ClosedProposal), 368);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, voters), 312);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, voterStake), 320);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, yesVotes), 328);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, noVotes), 336);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, eligibleMembers), 344);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, eligibleStake), 352);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, closedEpoch), 360);
    EXPECT_EQ(offsetof(BITEDAO::ClosedProposal, result), 362);
    EXPECT_EQ(sizeof(BITEDAO::GetHistory_output), 23560);
    EXPECT_EQ(offsetof(BITEDAO::GetHistory_output, closedCount), 23552);

    // Log messages (only bytes before _terminator are logged)
    EXPECT_EQ(offsetof(BITEDAO::Logger, type), 4);
    EXPECT_EQ(offsetof(BITEDAO::Logger, who), 8);
    EXPECT_EQ(offsetof(BITEDAO::Logger, proposalId), 40);
    EXPECT_EQ(offsetof(BITEDAO::Logger, amount), 48);
    EXPECT_EQ(offsetof(BITEDAO::Logger, extra), 56);
    EXPECT_EQ(offsetof(BITEDAO::Logger, _terminator), 64);
    EXPECT_EQ(offsetof(BITEDAO::ProposalLogger, proposer), 8);
    EXPECT_EQ(offsetof(BITEDAO::ProposalLogger, proposalId), 40);
    EXPECT_EQ(offsetof(BITEDAO::ProposalLogger, value), 48);
    EXPECT_EQ(offsetof(BITEDAO::ProposalLogger, settingKey), 56);
    EXPECT_EQ(offsetof(BITEDAO::ProposalLogger, url), 64);
    EXPECT_EQ(offsetof(BITEDAO::ProposalLogger, _terminator), 320);
    EXPECT_EQ(offsetof(BITEDAO::DistributionLogger, revenue), 8);
    EXPECT_EQ(offsetof(BITEDAO::DistributionLogger, toShareholders), 16);
    EXPECT_EQ(offsetof(BITEDAO::DistributionLogger, toMembers), 24);
    EXPECT_EQ(offsetof(BITEDAO::DistributionLogger, burned), 32);
    EXPECT_EQ(offsetof(BITEDAO::DistributionLogger, _terminator), 40);
    EXPECT_EQ(offsetof(BITEDAO::SettingLogger, contractId), 8);
    EXPECT_EQ(offsetof(BITEDAO::SettingLogger, settingKey), 40);
    EXPECT_EQ(offsetof(BITEDAO::SettingLogger, lower), 48);
    EXPECT_EQ(offsetof(BITEDAO::SettingLogger, upper), 56);
    EXPECT_EQ(offsetof(BITEDAO::SettingLogger, _terminator), 64);
}
