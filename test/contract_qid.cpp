#define NO_UEFI

#include "contract_testing.h"
#include "test_util.h"

namespace
{
class QidLoggingEnv : public ::testing::Environment
{
public:
    void SetUp() override { __pauseLogMessage(); }
};
::testing::Environment* const qidLoggingEnv = ::testing::AddGlobalTestEnvironment(new QidLoggingEnv);
}

static const id QID_SELF = id(QID_CONTRACT_INDEX, 0, 0, 0);
static const id QID_DAO_SELF = id(BITEDAO_CONTRACT_INDEX, 0, 0, 0);
static const sint64 BASE = 10000000LL;
static const sint64 ACTION_FEE = 100;

static id qidUser(uint64 i)
{
    return id(i + 900, i * 19 + 7, i + 33, i * 23 + 11);
}

static QID::NameKey qn(const char* s)
{
    QID::NameKey k{ 0, 0 };
    for (int i = 0; s[i] && i < 16; i++)
    {
        if (i < 8)
            k.lo |= (uint64)(unsigned char)s[i] << (8 * i);
        else
            k.hi |= (uint64)(unsigned char)s[i] << (8 * (i - 8));
    }
    return k;
}

// 8 character name for index i: "N" + 7 characters (base 36)
static QID::NameKey indexName(uint64 i)
{
    char s[9];
    s[0] = 'N';
    for (int p = 7; p >= 1; p--)
    {
        uint64 d = i % 36;
        s[p] = (char)(d < 10 ? '0' + d : 'A' + d - 10);
        i /= 36;
    }
    s[8] = 0;
    return qn(s);
}

class ContractTestingQid : protected ContractTesting
{
public:
    bool biteIssued = false;

    ContractTestingQid()
    {
        initEmptySpectrum();
        initEmptyUniverse();
        system.epoch = contractDescriptions[QID_CONTRACT_INDEX].constructionEpoch;

        INIT_CONTRACT(QX);
        callSystemProcedure(QX_CONTRACT_INDEX, INITIALIZE);
        INIT_CONTRACT(BITEDAO);
        callSystemProcedure(BITEDAO_CONTRACT_INDEX, INITIALIZE);
        INIT_CONTRACT(QID);
        callSystemProcedure(QID_CONTRACT_INDEX, INITIALIZE);
        callSystemProcedure(QID_CONTRACT_INDEX, BEGIN_EPOCH);
    }

    QID::StateData* qidState() { return (QID::StateData*)contractStates[QID_CONTRACT_INDEX]; }
    BITEDAO::StateData* daoState() { return (BITEDAO::StateData*)contractStates[BITEDAO_CONTRACT_INDEX]; }
    uint16 epoch() const { return system.epoch; }

    // END_EPOCH runs from the highest contract index down, BEGIN_EPOCH from the lowest up.
    void endEpoch()
    {
        callSystemProcedure(QID_CONTRACT_INDEX, END_EPOCH);
        callSystemProcedure(BITEDAO_CONTRACT_INDEX, END_EPOCH);
        system.epoch++;
        callSystemProcedure(QID_CONTRACT_INDEX, BEGIN_EPOCH);
    }

    void endEpochQidOnly() { callSystemProcedure(QID_CONTRACT_INDEX, END_EPOCH); }

    // ---- QID calls ----

    QID::RegisterName_output reg(const id& who, const char* name, sint64 reward = -1, uint64 royalty = 0)
    {
        return regKey(who, qn(name), reward, royalty);
    }

    QID::RegisterName_output regKey(const id& who, const QID::NameKey& name, sint64 reward = -1, uint64 royalty = 0)
    {
        if (reward < 0)
            reward = getName(name).price;
        QID::RegisterName_input input{ name, royalty };
        QID::RegisterName_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 1, input, output, who, reward);
        return output;
    }

    uint8 transfer(const id& who, const char* name, const id& to, sint64 reward = ACTION_FEE) { return transferKey(who, qn(name), to, reward); }

    uint8 transferKey(const id& who, const QID::NameKey& name, const id& to, sint64 reward = ACTION_FEE)
    {
        QID::TransferName_input input{ name, to };
        QID::TransferName_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 2, input, output, who, reward);
        return output.returnCode;
    }

    uint8 setSalePrice(const id& who, const char* name, sint64 price, sint64 reward = ACTION_FEE) { return setSalePriceKey(who, qn(name), price, reward); }

    uint8 setSalePriceKey(const id& who, const QID::NameKey& name, sint64 price, sint64 reward = ACTION_FEE)
    {
        QID::SetSalePrice_input input{ name, price };
        QID::SetSalePrice_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 3, input, output, who, reward);
        return output.returnCode;
    }

    // unbindCount as the buyer read it; by default the current one.
    uint8 buy(const id& who, const char* name, sint64 maxPrice, sint64 reward, sint64 unbindCount = -1)
    {
        QID::BuyName_input input{ qn(name), maxPrice, unbindCount < 0 ? nameAssetsKey(qn(name)).unbindCount : (uint64)unbindCount };
        QID::BuyName_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 4, input, output, who, reward);
        return output.returnCode;
    }

    // Sends the offer amount plus the action fee.
    uint8 offerKey(const id& who, const QID::NameKey& name, sint64 amount, sint64 unbindCount = -1, sint64 fee = ACTION_FEE)
    {
        QID::MakeOffer_input input{ name, unbindCount < 0 ? nameAssetsKey(name).unbindCount : (uint64)unbindCount };
        QID::MakeOffer_output output;
        increaseEnergy(who, amount + fee);
        invokeUserProcedure(QID_CONTRACT_INDEX, 5, input, output, who, amount + fee);
        return output.returnCode;
    }

    uint8 offer(const id& who, const char* name, sint64 amount, sint64 unbindCount = -1, sint64 fee = ACTION_FEE) { return offerKey(who, qn(name), amount, unbindCount, fee); }

    uint8 cancelOffer(const id& who, const char* name, sint64 reward = ACTION_FEE)
    {
        QID::CancelOffer_input input{ qn(name) };
        QID::CancelOffer_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 6, input, output, who, reward);
        return output.returnCode;
    }

    uint8 acceptOffer(const id& who, const char* name, sint64 reward = ACTION_FEE)
    {
        QID::AcceptOffer_input input{ qn(name) };
        QID::AcceptOffer_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 7, input, output, who, reward);
        return output.returnCode;
    }

    QID::GetInfo_output info()
    {
        QID::GetInfo_input input;
        QID::GetInfo_output output;
        callFunction(QID_CONTRACT_INDEX, 1, input, output);
        return output;
    }

    QID::GetName_output getName(const QID::NameKey& name, const id& wallet = NULL_ID)
    {
        QID::GetName_input input{ name, wallet };
        QID::GetName_output output;
        callFunction(QID_CONTRACT_INDEX, 2, input, output);
        return output;
    }

    QID::GetName_output name(const char* s, const id& wallet = NULL_ID) { return getName(qn(s), wallet); }

    QID::GetNamesOf_output namesOf(const id& wallet)
    {
        QID::GetNamesOf_input input{ wallet };
        QID::GetNamesOf_output output;
        callFunction(QID_CONTRACT_INDEX, 3, input, output);
        return output;
    }

    QID::GetListings_output listings(sint64 afterIndex = NULL_INDEX)
    {
        QID::GetListings_input input{ afterIndex };
        QID::GetListings_output output;
        callFunction(QID_CONTRACT_INDEX, 4, input, output);
        return output;
    }

    QID::GetOffers_output offers(sint64 afterIndex = NULL_INDEX)
    {
        QID::GetOffers_input input{ afterIndex };
        QID::GetOffers_output output;
        callFunction(QID_CONTRACT_INDEX, 5, input, output);
        return output;
    }

    QID::GetNameById_output byId(uint64 nameId)
    {
        QID::GetNameById_input input{ nameId };
        QID::GetNameById_output output;
        callFunction(QID_CONTRACT_INDEX, 7, input, output);
        return output;
    }

    QID::GetNames_output names(sint64 afterIndex = NULL_INDEX)
    {
        QID::GetNames_input input{ afterIndex };
        QID::GetNames_output output;
        callFunction(QID_CONTRACT_INDEX, 6, input, output);
        return output;
    }

    // ---- QX and BITEDAO ----

    sint64 issueQxAsset(const id& who, uint64 assetName, sint64 numberOfShares)
    {
        QX::IssueAsset_input input{ assetName, numberOfShares, 0, 0 };
        QX::IssueAsset_output output;
        increaseEnergy(who, 1000000000LL);
        invokeUserProcedure(QX_CONTRACT_INDEX, 1, input, output, who, 1000000000LL);
        return output.issuedNumberOfShares;
    }

    // Gives shares from one wallet to another on QX (QX transfer fee 100).
    sint64 qxGive(const Asset& asset, const id& from, sint64 numberOfShares, const id& to)
    {
        QX::TransferShareOwnershipAndPossession_input in;
        QX::TransferShareOwnershipAndPossession_output out;
        in.assetName = asset.assetName;
        in.issuer = asset.issuer;
        in.newOwnerAndPossessor = to;
        in.numberOfShares = numberOfShares;
        increaseEnergy(from, 100);
        invokeUserProcedure(QX_CONTRACT_INDEX, 2, in, out, from, 100);
        return out.transferredNumberOfShares;
    }

    // Gives the management rights of shares to QID on QX.
    sint64 toQid(const Asset& asset, const id& who, sint64 numberOfShares)
    {
        QX::TransferShareManagementRights_input in;
        QX::TransferShareManagementRights_output out;
        in.asset = asset;
        in.newManagingContractIndex = QID_CONTRACT_INDEX;
        in.numberOfShares = numberOfShares;
        increaseEnergy(who, 1);
        invokeUserProcedure(QX_CONTRACT_INDEX, 9, in, out, who, 0);
        return out.transferredNumberOfShares;
    }

    sint64 sharesUnder(const Asset& asset, const id& who, uint16 managingContract)
    {
        return numberOfPossessedShares(asset.assetName, asset.issuer, who, who, managingContract, managingContract);
    }

    uint8 bind(const id& who, const char* name, const Asset& asset, sint64 amount, sint64 reward = ACTION_FEE)
    {
        return bindKey(who, qn(name), asset, amount, reward);
    }

    uint8 bindKey(const id& who, const QID::NameKey& name, const Asset& asset, sint64 amount, sint64 reward = ACTION_FEE)
    {
        QID::BindAsset_input input{ name, asset, amount };
        QID::BindAsset_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 8, input, output, who, reward);
        return output.returnCode;
    }

    uint8 unbind(const id& who, const char* name, const Asset& asset, sint64 amount, sint64 reward = ACTION_FEE)
    {
        QID::UnbindAsset_input input{ qn(name), asset, amount };
        QID::UnbindAsset_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 9, input, output, who, reward);
        return output.returnCode;
    }

    // Common TransferShareManagementRights procedure of QID: free shares to another contract (QX fee 100).
    sint64 moveOut(const id& who, const Asset& asset, sint64 amount, uint32 toContract = QX_CONTRACT_INDEX, sint64 reward = 100)
    {
        QID::TransferShareManagementRights_input input{ asset, amount, toContract };
        QID::TransferShareManagementRights_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 10, input, output, who, reward);
        return output.transferredNumberOfShares;
    }

    uint8 setMessagePrice(const id& who, const char* name, sint64 price, sint64 reward = ACTION_FEE)
    {
        return setMessagePriceKey(who, qn(name), price, reward);
    }

    uint8 setMessagePriceKey(const id& who, const QID::NameKey& name, sint64 price, sint64 reward = ACTION_FEE)
    {
        QID::SetMessagePrice_input input{ name, price };
        QID::SetMessagePrice_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 11, input, output, who, reward);
        return output.returnCode;
    }

    uint8 sendMessageBytes(const id& who, const char* from, const char* to, const std::vector<uint8>& bytes, sint64 reward)
    {
        QID::SendMessage_input input;
        setMemory(input, 0);
        input.from = qn(from);
        input.to = qn(to);
        for (uint64 i = 0; i < bytes.size() && i < QID_MESSAGE_BYTES; i++)
            input.text.set(i, bytes[i]);
        QID::SendMessage_output output;
        increaseEnergy(who, reward);
        invokeUserProcedure(QID_CONTRACT_INDEX, 12, input, output, who, reward);
        return output.returnCode;
    }

    uint8 sendMessage(const id& who, const char* from, const char* to, const std::string& text, sint64 reward)
    {
        return sendMessageBytes(who, from, to, std::vector<uint8>(text.begin(), text.end()), reward);
    }

    QID::GetNameAssets_output nameAssetsKey(const QID::NameKey& name)
    {
        QID::GetNameAssets_input input{ name };
        QID::GetNameAssets_output output;
        callFunction(QID_CONTRACT_INDEX, 8, input, output);
        return output;
    }

    QID::GetNameAssets_output nameAssets(const char* name)
    {
        QID::GetNameAssets_input input{ qn(name) };
        QID::GetNameAssets_output output;
        callFunction(QID_CONTRACT_INDEX, 8, input, output);
        return output;
    }

    QID::GetFreeAssets_output freeAssets(const id& wallet, const Asset& asset)
    {
        QID::GetFreeAssets_input input{ wallet, asset };
        QID::GetFreeAssets_output output;
        callFunction(QID_CONTRACT_INDEX, 9, input, output);
        return output;
    }

    void stakeInDao(const id& member, sint64 amount)
    {
        const id biteIssuer = daoState()->bite.issuer;
        const Asset bite{ biteIssuer, BITEDAO_BITE_ASSET_NAME };
        if (!biteIssued)
        {
            EXPECT_EQ(issueQxAsset(biteIssuer, BITEDAO_BITE_ASSET_NAME, 10000000000LL), 10000000000LL);
            biteIssued = true;
        }
        QX::TransferShareOwnershipAndPossession_input tin;
        QX::TransferShareOwnershipAndPossession_output tout;
        tin.assetName = bite.assetName;
        tin.issuer = bite.issuer;
        tin.newOwnerAndPossessor = member;
        tin.numberOfShares = amount;
        increaseEnergy(biteIssuer, 100);
        invokeUserProcedure(QX_CONTRACT_INDEX, 2, tin, tout, biteIssuer, 100);
        EXPECT_EQ(tout.transferredNumberOfShares, amount);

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
        in.targetContract = QID_CONTRACT_INDEX;
        in.settingNumber = setting;
        BITEDAO::SubmitProposal_output out;
        increaseEnergy(member, 1000000);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 2, in, out, member, 1000000);
        return out;
    }

    uint8 daoVote(const id& member, uint64 slot, uint64 proposalId, uint8 choice = BITEDAO_VOTE_YES)
    {
        BITEDAO::Vote_input in{ slot, proposalId, choice };
        BITEDAO::Vote_output out;
        increaseEnergy(member, 10000);
        invokeUserProcedure(BITEDAO_CONTRACT_INDEX, 3, in, out, member, 10000);
        return out.returnCode;
    }

    BITEDAO::GetProposals_output daoProposals()
    {
        BITEDAO::GetProposals_input in;
        BITEDAO::GetProposals_output out;
        callFunction(BITEDAO_CONTRACT_INDEX, 6, in, out);
        return out;
    }

    BITEDAO::GetRegisteredSettings_output daoRegistered()
    {
        BITEDAO::GetRegisteredSettings_input input{ NULL_INDEX };
        BITEDAO::GetRegisteredSettings_output output;
        callFunction(BITEDAO_CONTRACT_INDEX, 5, input, output);
        return output;
    }

    // Wallet lists, escrow and balance must match the tables.
    void checkConsistency()
    {
        QID::StateData* s = qidState();
        uint64 listed = 0;
        for (sint64 i = s->wallets.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = s->wallets.nextElementIndex(i))
        {
            const QID::WalletNames& w = s->wallets.value(i);
            EXPECT_GT(w.count, 0ULL);
            EXPECT_LE(w.count, QID_NAMES_PER_WALLET);
            for (uint64 k = 0; k < w.count; k++)
            {
                const uint64 nameId = w.nameIds.get(k);
                EXPECT_GE(nameId, 1ULL);
                EXPECT_LE(nameId, s->totalRegistered);
                QID::NameRecord r;
                EXPECT_TRUE(s->names.get(s->nameById.get(nameId), r));
                EXPECT_EQ(r.owner, s->wallets.key(i));
                EXPECT_EQ(r.nameId, nameId);
            }
            listed += w.count;
        }
        EXPECT_EQ(listed, s->names.population());
        EXPECT_EQ(s->totalRegistered, s->names.population());
        // Side tables use ids of registered names
        for (sint64 i = s->listings.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = s->listings.nextElementIndex(i))
            EXPECT_TRUE(s->names.contains(s->nameById.get(s->listings.key(i))));
        uint64 escrow = 0;
        for (sint64 i = s->offers.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = s->offers.nextElementIndex(i))
            escrow += (uint64)s->offers.value(i).amount;
        EXPECT_EQ(escrow, s->offerEscrow);
        EXPECT_GE(getBalance(QID_SELF), (sint64)s->offerEscrow);
        for (sint64 i = s->messagePrices.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = s->messagePrices.nextElementIndex(i))
            EXPECT_TRUE(s->names.contains(s->nameById.get(s->messagePrices.key(i))));

        // Bound assets: at most 8 per name, every amount positive, and every owner has at least
        // the bound shares under QID management
        uint64 bindingCount = 0;
        std::vector<std::pair<id, QID::AssetBinding>> totals;
        if (s->bindings.population() > 0)
        {
            for (sint64 i = s->names.nextElementIndex(NULL_INDEX); i != NULL_INDEX; i = s->names.nextElementIndex(i))
            {
                const QID::NameRecord& r = s->names.value(i);
                uint64 n = 0;
                for (sint64 b = s->bindings.headIndex(id(r.nameId, 0, 0, 0)); b != NULL_INDEX; b = s->bindings.nextElementIndex(b))
                {
                    const QID::AssetBinding ab = s->bindings.element(b);
                    EXPECT_GT(ab.amount, 0);
                    n++;
                    bool found = false;
                    for (auto& t : totals)
                    {
                        if (t.first == r.owner && t.second.asset.issuer == ab.asset.issuer && t.second.asset.assetName == ab.asset.assetName)
                        {
                            t.second.amount += ab.amount;
                            found = true;
                        }
                    }
                    if (!found)
                        totals.push_back({ r.owner, ab });
                }
                EXPECT_LE(n, QID_MAX_ASSETS_PER_NAME);
                bindingCount += n;
            }
        }
        EXPECT_EQ(bindingCount, s->bindings.population());
        for (const auto& t : totals)
            EXPECT_GE(sharesUnder(t.second.asset, t.first, QID_CONTRACT_INDEX), t.second.amount);
    }
};

// ---------------------------------------------------------------- names and prices

TEST(ContractQid, NameRulesAndPrices)
{
    ContractTestingQid t;
    EXPECT_EQ(t.name("ABC").status, QID_STATUS_FREE);
    EXPECT_EQ(t.name("ABC").price, 1000000000LL);       // 3: 100x
    EXPECT_EQ(t.name("ABCD").price, 750000000LL);       // 4: 75x
    EXPECT_EQ(t.name("ABCDE").price, 500000000LL);      // 5: 50x
    EXPECT_EQ(t.name("ABCDEF").price, 250000000LL);     // 6: 25x
    EXPECT_EQ(t.name("ABCDEFG").price, 50000000LL);     // 7: 5x
    EXPECT_EQ(t.name("ABCDEFGH").price, 10000000LL);    // 8+: 1x
    EXPECT_EQ(t.name("ABCDEFGHIJKLMNO").price, 10000000LL);
    EXPECT_EQ(t.name("ABCDEFGHIJKLMNO").length, 15ULL);
    EXPECT_EQ(t.name("1A2").status, QID_STATUS_FREE);
    EXPECT_EQ(t.name("123").status, QID_STATUS_FREE);

    EXPECT_EQ(t.name("AB").status, QID_STATUS_INVALID);              // too short
    EXPECT_EQ(t.name("ABCDEFGHIJKLMNOP").status, QID_STATUS_INVALID); // 16 characters
    EXPECT_EQ(t.name("abc").status, QID_STATUS_INVALID);             // lower case
    EXPECT_EQ(t.name("AB-C").status, QID_STATUS_INVALID);
    EXPECT_EQ(t.name("AB_C").status, QID_STATUS_INVALID);
    EXPECT_EQ(t.name("AB C").status, QID_STATUS_INVALID);
    QID::NameKey gap = qn("ABC");
    gap.lo |= 68ULL << 32; // "ABC\0D": character after a zero byte
    EXPECT_EQ(t.getName(gap).status, QID_STATUS_INVALID);

    const id a = qidUser(1);
    EXPECT_EQ(t.reg(a, "AB-C", 1000000000LL).returnCode, QID_ERROR_INVALID_NAME);
    EXPECT_EQ(getBalance(a), 1000000000LL); // refunded
}

TEST(ContractQid, RegisterName)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2);

    EXPECT_EQ(t.reg(a, "ALICE", 499999999).returnCode, QID_ERROR_INSUFFICIENT_FUNDS);
    EXPECT_EQ(t.reg(a, "ALICE", -1, 51).returnCode, QID_ERROR_ROYALTY_TOO_HIGH); // max 5 percent
    EXPECT_EQ(getBalance(QID_SELF), 0);

    const sint64 before = getBalance(a);
    QID::RegisterName_output out = t.reg(a, "ALICE", 500000007, 50);
    EXPECT_EQ(out.returnCode, QID_OK);
    EXPECT_EQ(out.price, 500000000LL);
    EXPECT_EQ(out.nameId, 1ULL);
    EXPECT_EQ(getBalance(a) - before, 500000007 - 500000000); // helper added the reward, the excess came back
    EXPECT_EQ(getBalance(QID_SELF), 500000000LL);

    QID::GetName_output n = t.name("ALICE");
    EXPECT_EQ(n.status, QID_STATUS_OWNED);
    EXPECT_EQ(n.record.owner, a);
    EXPECT_EQ(n.record.creator, a);
    EXPECT_EQ(n.record.royaltyPermille, 50ULL);
    EXPECT_EQ(t.reg(b, "ALICE").returnCode, QID_ERROR_NAME_TAKEN);
    EXPECT_EQ(t.name("ALICE", b).registerCode, QID_ERROR_NAME_TAKEN);

    EXPECT_EQ(n.record.nameId, 1ULL);
    QID::GetNamesOf_output list = t.namesOf(a);
    EXPECT_EQ(list.count, 1ULL);
    EXPECT_TRUE(list.names.get(0) == qn("ALICE"));
    EXPECT_EQ(list.nameIds.get(0), 1U);

    // Ids are permanent and given in order
    EXPECT_EQ(t.reg(b, "BOB").nameId, 2ULL);
    QID::GetNameById_output byId = t.byId(1);
    EXPECT_TRUE(byId.exists);
    EXPECT_TRUE(byId.name == qn("ALICE"));
    EXPECT_EQ(byId.record.owner, a);
    EXPECT_FALSE(t.byId(0).exists);
    EXPECT_FALSE(t.byId(3).exists);
    EXPECT_EQ(t.info().nameCount, 2ULL);
    EXPECT_EQ(t.info().totalIncome, 1500000000ULL);
    t.checkConsistency();
}

TEST(ContractQid, ContractAndAssetNamesAreProtected)
{
    ContractTestingQid t;
    const id issuer = qidUser(1), other = qidUser(2);

    // Contract shares have the zero issuer: nobody can take the name, also new contracts later
    std::vector<std::pair<m256i, unsigned int>> shares{ { qidUser(50), 676 } };
    issueContractShares(QID_CONTRACT_INDEX, shares);
    EXPECT_EQ(t.name("QID").status, QID_STATUS_CONTRACT_NAME);
    EXPECT_EQ(t.reg(other, "QID", 1000000000LL).returnCode, QID_ERROR_CONTRACT_NAME);
    EXPECT_EQ(t.name("QX").status, QID_STATUS_INVALID); // 2 characters anyway

    // Asset name: only an issuer of the asset can take it
    EXPECT_EQ(t.issueQxAsset(issuer, assetNameFromString("PEPE"), 1000), 1000);
    EXPECT_EQ(t.name("PEPE").status, QID_STATUS_ASSET_NAME);
    EXPECT_EQ(t.name("PEPE", other).registerCode, QID_ERROR_ASSET_NAME);
    EXPECT_EQ(t.name("PEPE", issuer).registerCode, QID_OK);
    EXPECT_EQ(t.reg(other, "PEPE", 0).returnCode, QID_ERROR_INSUFFICIENT_FUNDS); // payment is checked before the asset scan
    EXPECT_EQ(t.reg(other, "PEPE").returnCode, QID_ERROR_ASSET_NAME);
    EXPECT_EQ(t.reg(issuer, "PEPE").returnCode, QID_OK);

    // Names that cannot be asset names are not checked: 8+ characters or starting with a digit
    EXPECT_EQ(t.issueQxAsset(issuer, assetNameFromString("TOKEN"), 1000), 1000);
    EXPECT_EQ(t.name("TOKENTOKEN").status, QID_STATUS_FREE);
    EXPECT_EQ(t.name("1TOKEN").status, QID_STATUS_FREE);

    // An asset issued after the name was taken does not affect it
    EXPECT_EQ(t.reg(other, "LATER").returnCode, QID_OK);
    EXPECT_EQ(t.issueQxAsset(issuer, assetNameFromString("LATER"), 1000), 1000);
    EXPECT_EQ(t.name("LATER").status, QID_STATUS_OWNED);
    EXPECT_EQ(t.name("LATER").record.owner, other);
}

// QUBIC, QUBICNETWORK and QUBICORG are never given, not even to an issuer of an asset with that name.
TEST(ContractQid, ProtectedNames)
{
    ContractTestingQid t;
    const id a = qidUser(1);
    for (const char* r : { "QUBIC", "QUBICNETWORK", "QUBICORG" })
    {
        EXPECT_EQ(t.name(r).status, QID_STATUS_PROTECTED);
        EXPECT_EQ(t.reg(a, r, 1000000000LL).returnCode, QID_ERROR_PROTECTED);
    }
    EXPECT_EQ(t.issueQxAsset(a, assetNameFromString("QUBIC"), 1000), 1000);
    EXPECT_EQ(t.name("QUBIC", a).registerCode, QID_ERROR_PROTECTED);
    EXPECT_EQ(t.reg(a, "QUBIC", 1000000000LL).returnCode, QID_ERROR_PROTECTED);

    // Other names are free: first come, or the issuer if it is an asset name
    EXPECT_EQ(t.name("ADMIN").status, QID_STATUS_FREE);
    EXPECT_EQ(t.name("QUBICS").status, QID_STATUS_FREE);
    EXPECT_EQ(t.issueQxAsset(a, assetNameFromString("CFB"), 1000), 1000);
    EXPECT_EQ(t.name("CFB", a).registerCode, QID_OK);
    EXPECT_EQ(t.name("CFB", qidUser(2)).registerCode, QID_ERROR_ASSET_NAME);
    EXPECT_EQ(getBalance(QID_SELF), 0);
}

TEST(ContractQid, WalletLimit)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2);
    for (uint64 i = 0; i < 8; i++)
        EXPECT_EQ(t.regKey(a, indexName(i)).returnCode, QID_OK);
    EXPECT_EQ(t.getName(indexName(8), a).registerCode, QID_ERROR_WALLET_FULL);
    EXPECT_EQ(t.getName(indexName(8), b).registerCode, QID_OK);
    EXPECT_EQ(t.regKey(a, indexName(8)).returnCode, QID_ERROR_WALLET_FULL);
    EXPECT_EQ(t.namesOf(a).count, 8ULL);

    EXPECT_EQ(t.regKey(b, indexName(8)).returnCode, QID_OK);
    EXPECT_EQ(t.transferKey(b, indexName(8), a), QID_ERROR_WALLET_FULL);
    t.checkConsistency();
}

// Contracts cannot own names or make offers: payments and refunds only go to wallets.
TEST(ContractQid, ContractsCannotOwnOrBid)
{
    ContractTestingQid t;
    const id contract(QX_CONTRACT_INDEX, 0, 0, 0);
    const id a = qidUser(1);
    const sint64 before = getBalance(contract);
    EXPECT_EQ(t.name("MACHINE", contract).registerCode, QID_ERROR_INVALID_INPUT); // GetName says the same as RegisterName
    EXPECT_EQ(t.name("MACHINE", a).registerCode, QID_OK);
    EXPECT_EQ(t.reg(contract, "MACHINE").returnCode, QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.reg(a, "HUMAN").returnCode, QID_OK);
    EXPECT_EQ(t.transfer(a, "HUMAN", contract), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.offer(contract, "HUMAN", 1000000000LL), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.setSalePrice(a, "HUMAN", 900000000LL), QID_OK);
    EXPECT_EQ(t.buy(contract, "HUMAN", 900000000LL, 900000000LL), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(getBalance(contract) - before, t.name("MACHINE").price + 1000000000LL + ACTION_FEE + 900000000LL); // all refunded
    EXPECT_EQ(t.name("HUMAN").record.owner, a);
    t.checkConsistency();
}

// ---------------------------------------------------------------- owner actions

TEST(ContractQid, TransferAndSalePriceReset)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2);
    EXPECT_EQ(t.reg(a, "ALICE").returnCode, QID_OK);
    EXPECT_EQ(t.reg(a, "ALICE2").returnCode, QID_OK);
    EXPECT_EQ(t.setSalePrice(a, "ALICE", 5000000000LL), QID_OK);

    EXPECT_EQ(t.transfer(b, "ALICE", b), QID_ERROR_NOT_OWNER);
    EXPECT_EQ(t.transfer(a, "ALICE", NULL_ID), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.transfer(a, "ALICE", a), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.transfer(a, "NOBODY", b), QID_ERROR_NOT_REGISTERED);
    EXPECT_EQ(t.transfer(a, "ALICE", b, ACTION_FEE - 1), QID_ERROR_INSUFFICIENT_FUNDS);
    EXPECT_EQ(t.transfer(a, "ALICE", b), QID_OK);

    // New owner: the sale price is reset, the lists are updated
    QID::GetName_output n = t.name("ALICE");
    EXPECT_EQ(n.record.owner, b);
    EXPECT_EQ(n.record.creator, a);
    EXPECT_EQ(n.salePrice, 0);
    EXPECT_EQ(t.namesOf(a).count, 1ULL);
    EXPECT_TRUE(t.namesOf(a).names.get(0) == qn("ALICE2"));
    EXPECT_EQ(t.namesOf(b).count, 1ULL);

    // Actions that change nothing are refused and refunded, no fee
    sint64 before = getBalance(b);
    EXPECT_EQ(t.setSalePrice(b, "ALICE", 0), QID_ERROR_NO_CHANGE);
    EXPECT_EQ(t.setSalePrice(b, "ALICE", 7000000000LL), QID_OK);
    EXPECT_EQ(t.setSalePrice(b, "ALICE", 7000000000LL), QID_ERROR_NO_CHANGE);
    EXPECT_EQ(getBalance(b) - before, 2 * ACTION_FEE); // 3 calls given the fee by the helper, 2 without change refunded
    EXPECT_EQ(t.setSalePrice(b, "ALICE", 0), QID_OK);

    // A wallet whose last name leaves has no entry anymore
    EXPECT_EQ(t.transfer(a, "ALICE2", b), QID_OK);
    EXPECT_EQ(t.namesOf(a).count, 0ULL);
    EXPECT_EQ(t.info().walletCount, 1ULL);
    t.checkConsistency();
}

TEST(ContractQid, SaleWithCommissionAndRoyalty)
{
    ContractTestingQid t;
    const id creator = qidUser(1), seller = qidUser(2), buyer = qidUser(3);
    EXPECT_EQ(t.reg(creator, "BRAND", -1, 50).returnCode, QID_OK); // royalty 5 percent
    EXPECT_EQ(t.transfer(creator, "BRAND", seller), QID_OK);

    EXPECT_EQ(t.buy(buyer, "BRAND", 1000000000LL, 1000000000LL), QID_ERROR_NOT_FOR_SALE);
    EXPECT_EQ(t.setSalePrice(buyer, "BRAND", 1000000000LL), QID_ERROR_NOT_OWNER);
    EXPECT_EQ(t.setSalePrice(seller, "BRAND", -5), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.setSalePrice(seller, "BRAND", 1000000000LL), QID_OK);
    EXPECT_EQ(t.listings().count, 1ULL);
    EXPECT_EQ(t.listings().entries.get(0).owner, seller);

    EXPECT_EQ(t.buy(seller, "BRAND", 1000000000LL, 1000000000LL), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.buy(buyer, "BRAND", 999999999LL, 1000000000LL), QID_ERROR_PRICE_CHANGED);
    EXPECT_EQ(t.buy(buyer, "BRAND", 1000000000LL, 999999999LL), QID_ERROR_INSUFFICIENT_FUNDS);

    const sint64 creatorBefore = getBalance(creator), sellerBefore = getBalance(seller), qidBefore = getBalance(QID_SELF);
    const sint64 buyerBefore = getBalance(buyer);
    EXPECT_EQ(t.buy(buyer, "BRAND", 1000000000LL, 1000000123LL), QID_OK);
    EXPECT_EQ(getBalance(creator) - creatorBefore, 50000000LL);  // royalty 5 percent
    EXPECT_EQ(getBalance(seller) - sellerBefore, 925000000LL);   // minus 2.5 percent commission and royalty
    EXPECT_EQ(getBalance(QID_SELF) - qidBefore, 25000000LL);     // commission
    EXPECT_EQ(getBalance(buyer) - buyerBefore, 123LL);           // helper gave price + 123, the excess came back
    EXPECT_EQ(t.name("BRAND").record.owner, buyer);
    EXPECT_EQ(t.name("BRAND").salePrice, 0);
    EXPECT_EQ(t.listings().count, 0ULL);
    EXPECT_EQ(t.info().totalRoyalties, 50000000ULL);
    t.checkConsistency();
}

TEST(ContractQid, OfferLifecycle)
{
    ContractTestingQid t;
    const id owner = qidUser(1), b1 = qidUser(2), b2 = qidUser(3);
    EXPECT_EQ(t.reg(owner, "BOB", -1, 0).returnCode, QID_OK); // 3 characters: price 1B, also the minimum offer

    EXPECT_EQ(t.offer(b1, "NOBODY", 1000000000LL), QID_ERROR_NOT_REGISTERED);
    EXPECT_EQ(t.offer(owner, "BOB", 1000000000LL), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.offer(b1, "BOB", 999999999LL), QID_ERROR_OFFER_TOO_LOW);
    EXPECT_EQ(t.offer(b1, "BOB", 1000000000LL, -1, ACTION_FEE - 1), QID_ERROR_OFFER_TOO_LOW); // the action fee comes on top
    const uint64 burnedBefore = t.info().totalBurned;
    EXPECT_EQ(getBalance(QID_SELF), 1000000000LL); // only the registration

    const sint64 b1Before = getBalance(b1);
    EXPECT_EQ(t.offer(b1, "BOB", 1000000000LL), QID_OK);
    EXPECT_EQ(t.offer(b2, "BOB", 1000000000LL), QID_ERROR_OFFER_TOO_LOW); // must be higher
    const sint64 b2Before = getBalance(b2);
    EXPECT_EQ(t.offer(b2, "BOB", 1200000000LL), QID_OK);
    EXPECT_EQ(getBalance(b1) - b1Before, 1000000000LL); // outbid: the offer is refunded, not the fee
    EXPECT_EQ(t.info().totalBurned - burnedBefore, 2ULL * ACTION_FEE); // two offers made: fees burned at once
    EXPECT_EQ(t.name("BOB").offer.bidder, b2);
    EXPECT_EQ(t.info().offerEscrow, 1200000000ULL);

    EXPECT_EQ(t.cancelOffer(b1, "BOB"), QID_ERROR_NOT_BIDDER);
    EXPECT_EQ(t.cancelOffer(b2, "BOB"), QID_OK);
    EXPECT_EQ(getBalance(b2) - b2Before, 1200000000LL); // offer back, fee kept
    EXPECT_EQ(t.info().offerEscrow, 0ULL);
    EXPECT_EQ(t.acceptOffer(owner, "BOB"), QID_ERROR_NO_OFFER);

    // Accept: commission 2.5 percent, royalty 0
    EXPECT_EQ(t.offer(b1, "BOB", 2000000000LL), QID_OK);
    EXPECT_EQ(t.acceptOffer(b2, "BOB"), QID_ERROR_NOT_OWNER);
    const sint64 ownerBefore = getBalance(owner);
    EXPECT_EQ(t.acceptOffer(owner, "BOB", ACTION_FEE), QID_OK);
    EXPECT_EQ(getBalance(owner) - ownerBefore, 1950000000LL);
    EXPECT_EQ(t.name("BOB").record.owner, b1);
    EXPECT_EQ(t.info().offerEscrow, 0ULL);
    t.checkConsistency();
}

TEST(ContractQid, OffersExpireAndBuyerOfferIsRefunded)
{
    ContractTestingQid t;
    const id owner = qidUser(1), bidder = qidUser(2), other = qidUser(3);
    EXPECT_EQ(t.reg(owner, "LONGNAME1").returnCode, QID_OK);
    EXPECT_EQ(t.reg(owner, "LONGNAME2").returnCode, QID_OK);

    // Offer duration 4 epochs at launch: valid in this epoch and the next three, refunded at the end of the fourth
    EXPECT_EQ(t.offer(bidder, "LONGNAME1", 10000000LL), QID_OK);
    for (int i = 0; i < 3; i++)
        t.endEpoch();
    EXPECT_EQ(t.name("LONGNAME1").offer.amount, 10000000LL);
    t.endEpoch();
    EXPECT_EQ(t.name("LONGNAME1").offer.amount, 0);
    EXPECT_EQ(getBalance(bidder), 10000000LL);

    // The bidder buys the name at its sale price: his offer comes back
    EXPECT_EQ(t.offer(bidder, "LONGNAME2", 30000000LL), QID_OK);
    EXPECT_EQ(t.setSalePrice(owner, "LONGNAME2", 20000000LL), QID_OK);
    const sint64 before = getBalance(bidder);
    EXPECT_EQ(t.buy(bidder, "LONGNAME2", 20000000LL, 20000000LL), QID_OK);
    EXPECT_EQ(getBalance(bidder) - before, 30000000LL); // helper gave 20M, spent 20M, offer 30M back
    EXPECT_EQ(t.info().offerEscrow, 0ULL);

    // An offer of somebody else stays with the name
    EXPECT_EQ(t.offer(other, "LONGNAME1", 50000000LL), QID_OK);
    EXPECT_EQ(t.transfer(owner, "LONGNAME1", bidder), QID_OK);
    EXPECT_EQ(t.name("LONGNAME1").offer.bidder, other);
    t.checkConsistency();
}

// Accepting an offer pays the royalty to the creator; a bidder whose wallet is full cannot get the name.
TEST(ContractQid, AcceptOfferWithRoyaltyAndFullWallet)
{
    ContractTestingQid t;
    const id creator = qidUser(1), seller = qidUser(2), bidder = qidUser(3), full = qidUser(4);
    EXPECT_EQ(t.reg(creator, "ROYAL", -1, 50).returnCode, QID_OK); // royalty 5 percent
    EXPECT_EQ(t.transfer(creator, "ROYAL", seller), QID_OK);
    EXPECT_EQ(t.offer(bidder, "ROYAL", 1000000000LL), QID_OK);
    const sint64 creatorBefore = getBalance(creator), sellerBefore = getBalance(seller);
    EXPECT_EQ(t.acceptOffer(seller, "ROYAL"), QID_OK);
    EXPECT_EQ(getBalance(creator) - creatorBefore, 50000000LL);
    EXPECT_EQ(getBalance(seller) - sellerBefore, 925000000LL); // minus 2.5 percent commission and the royalty
    EXPECT_EQ(t.name("ROYAL").record.owner, bidder);

    // The bidder fills the wallet after making the offer: accepting is refused, the offer stays
    EXPECT_EQ(t.reg(seller, "OTHERNAME").returnCode, QID_OK);
    EXPECT_EQ(t.offer(full, "OTHERNAME", BASE), QID_OK);
    for (uint64 i = 0; i < 8; i++)
        EXPECT_EQ(t.regKey(full, indexName(i)).returnCode, QID_OK);
    EXPECT_EQ(t.acceptOffer(seller, "OTHERNAME"), QID_ERROR_WALLET_FULL);
    EXPECT_EQ(t.name("OTHERNAME").record.owner, seller);
    EXPECT_EQ(t.name("OTHERNAME").offer.bidder, full);
    t.checkConsistency();
}

// ---------------------------------------------------------------- revenue

TEST(ContractQid, RevenueSplitKeepsEscrow)
{
    ContractTestingQid t;
    const id sh = qidUser(50);
    std::vector<std::pair<m256i, unsigned int>> shares{ { sh, 676 } };
    issueContractShares(QID_CONTRACT_INDEX, shares);
    increaseEnergy(sh, 1);

    EXPECT_EQ(t.reg(qidUser(1), "ABCD").returnCode, QID_OK);                   // 750M revenue
    EXPECT_EQ(t.offer(qidUser(2), "ABCD", 800000000LL), QID_OK);           // escrow
    const sint64 shBefore = getBalance(sh);
    t.endEpochQidOnly();

    // Revenue 750,000,000 (the offer's action fee was burned at once). 50 percent: 375,000,000 / 676 = 554,733 per share
    EXPECT_EQ(getBalance(sh) - shBefore, 554733LL * 676);
    EXPECT_EQ(getBalance(QID_DAO_SELF), 187500000LL); // 25 percent
    EXPECT_EQ(getBalance(QID_SELF), 800000000LL);      // only the offer is left
    EXPECT_EQ(t.info().totalBurned, (uint64)(ACTION_FEE + 750000000LL - 554733LL * 676 - 187500000LL));
    t.checkConsistency();
}

// QID shares sent to QID itself: their dividend comes back and is burned, and is counted only once.
TEST(ContractQid, OwnSharesHeldByQid)
{
    ContractTestingQid t;
    const id sh = qidUser(50);
    std::vector<std::pair<m256i, unsigned int>> shares{ { sh, 666 }, { QID_SELF, 10 } };
    issueContractShares(QID_CONTRACT_INDEX, shares);
    increaseEnergy(sh, 1);

    EXPECT_EQ(t.reg(qidUser(1), "ABCD").returnCode, QID_OK); // 750M revenue
    const sint64 shBefore = getBalance(sh);
    t.endEpochQidOnly();

    EXPECT_EQ(getBalance(sh) - shBefore, 554733LL * 666);
    EXPECT_EQ(getBalance(QID_DAO_SELF), 187500000LL);
    EXPECT_EQ(getBalance(QID_SELF), 0);
    EXPECT_EQ(t.info().totalDistributedToShareholders, 554733ULL * 666);
    EXPECT_EQ(t.info().totalBurned, (uint64)(750000000LL - 554733LL * 666 - 187500000LL));
    t.checkConsistency();
}

// ---------------------------------------------------------------- DAO settings

TEST(ContractQid, SettingsAreRegisteredInDao)
{
    ContractTestingQid t;
    BITEDAO::GetRegisteredSettings_output output = t.daoRegistered();
    int found = 0;
    for (uint64 i = 0; i < output.count; i++)
    {
        BITEDAO::RegisteredSetting r = output.entries.get(i);
        if (r.contractIndex != QID_CONTRACT_INDEX)
            continue;
        found++;
        if (r.settingNumber == QID_SETTING_BASE_PRICE)
        {
            EXPECT_EQ(r.lower, 1000000);
            EXPECT_EQ(r.upper, 100000000);
        }
        if (r.settingNumber == QID_SETTING_MULTIPLIERS)
        {
            EXPECT_EQ(r.lower, 1001001001001001LL);   // all 6 at the lower bound 1
            EXPECT_EQ(r.upper, 200200200200200200LL); // all 6 at the upper bound 200
            EXPECT_TRUE(r.hasValue == false);
        }
        if (r.settingNumber == QID_SETTING_NAMES_PER_WALLET)
        {
            EXPECT_EQ(r.lower, 1);
            EXPECT_EQ(r.upper, 16);
        }
        if (r.settingNumber == QID_SETTING_OFFER_EPOCHS)
        {
            EXPECT_EQ(r.lower, 2);
            EXPECT_EQ(r.upper, 12);
        }
        if (r.settingNumber == QID_SETTING_MESSAGE_MIN_PRICE)
        {
            EXPECT_EQ(r.lower, 100);
            EXPECT_EQ(r.upper, 100000);
        }
        if (r.settingNumber == QID_SETTING_MESSAGE_BURN)
        {
            EXPECT_EQ(r.lower, 5);
            EXPECT_EQ(r.upper, 50);
        }
        if (r.settingNumber == QID_SETTING_MESSAGE_MAX_BYTES)
        {
            EXPECT_EQ(r.lower, 128);
            EXPECT_EQ(r.upper, 512);
        }
    }
    EXPECT_EQ(found, (int)QID_SETTING_COUNT);
}

TEST(ContractQid, DaoDecisionsAndMultipliers)
{
    ContractTestingQid t;
    const id member = qidUser(100), member2 = qidUser(101);
    t.stakeInDao(member, 100000000);
    t.stakeInDao(member2, 20000000);
    t.endEpoch();
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 100075050025005001LL);

    // Base price 20M and all multipliers 60, 50, 50, 25, 5, 1 in one decision (a member holds one open proposal)
    BITEDAO::SubmitProposal_output p1 = t.daoPropose(member, QID_SETTING_BASE_PRICE, 20000000);
    BITEDAO::SubmitProposal_output p2 = t.daoPropose(member2, QID_SETTING_MULTIPLIERS, 60050050025005001LL);
    EXPECT_EQ(p1.returnCode, BITEDAO_OK);
    EXPECT_EQ(p2.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p1.slot, p1.proposalId), BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p2.slot, p2.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().settings.get(QID_SETTING_BASE_PRICE), 20000000);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 60050050025005001LL);
    EXPECT_EQ(t.info().multipliers.get(0), 60);
    EXPECT_EQ(t.info().multipliers.get(1), 50);
    EXPECT_EQ(t.info().multipliers.get(2), 50);
    EXPECT_EQ(t.info().multipliers.get(5), 1);
    EXPECT_EQ(t.name("ABC").price, 1200000000LL);
    EXPECT_EQ(t.name("ABCDEFGH").price, 20000000LL);

    // Above the registered bounds (a multiplier over 200): BITEDAO refuses the proposal
    EXPECT_EQ(t.daoPropose(member, QID_SETTING_MULTIPLIERS, 201075050025005001LL).returnCode, BITEDAO_ERROR_INVALID_PROPOSAL);

    // A shorter name cheaper than a longer one (4 characters 70 > 3 characters 60): passed, but not applied at all
    BITEDAO::SubmitProposal_output p3 = t.daoPropose(member, QID_SETTING_MULTIPLIERS, 60070050025005002LL);
    EXPECT_EQ(p3.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p3.slot, p3.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 60050050025005001LL);
    EXPECT_EQ(t.info().multipliers.get(5), 1);

    // A multiplier of 0 inside the packed range: not applied
    BITEDAO::SubmitProposal_output p4 = t.daoPropose(member, QID_SETTING_MULTIPLIERS, 100000050025005001LL);
    EXPECT_EQ(p4.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p4.slot, p4.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 60050050025005001LL);

    // Equal neighbours are allowed: 8+ characters 5 like 7 characters
    BITEDAO::SubmitProposal_output p5 = t.daoPropose(member, QID_SETTING_MULTIPLIERS, 60050050025005005LL);
    EXPECT_EQ(t.daoVote(member, p5.slot, p5.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().multipliers.get(5), 5);
    EXPECT_EQ(t.name("ABCDEFGH").price, 100000000LL);
}

// ---------------------------------------------------------------- shareholders

static const id QSH1 = qidUser(201);
static const id QSH2 = qidUser(202);
static const id QSH3 = qidUser(203);

class ContractTestingQidShareholders : public ContractTestingQid
{
public:
    ContractTestingQidShareholders()
    {
        std::vector<std::pair<m256i, unsigned int>> shares{ { QSH1, 400 }, { QSH2, 200 }, { QSH3, 76 } };
        issueContractShares(QID_CONTRACT_INDEX, shares);
        increaseEnergy(QSH1, 1000);
        increaseEnergy(QSH2, 1000);
        increaseEnergy(QSH3, 1000);
    }

    uint16 shPropose(const id& who, uint64 variable, sint64 value)
    {
        QID::ProposalDataT input;
        setMemory(input, 0);
        input.epoch = system.epoch;
        input.type = ProposalTypes::VariableYesNo;
        input.data.variableOptions.variable = variable;
        input.data.variableOptions.value = value;
        uint16 output;
        increaseEnergy(who, QID_SHAREHOLDER_PROPOSAL_FEE);
        invokeUserProcedure(QID_CONTRACT_INDEX, 65534, input, output, who, QID_SHAREHOLDER_PROPOSAL_FEE);
        return output;
    }

    void shVote(const id& who, uint16 proposalIndex, sint64 voteValue)
    {
        QID::GetShareholderProposal_input pin{ proposalIndex };
        QID::GetShareholderProposal_output pout;
        callFunction(QID_CONTRACT_INDEX, 65533, pin, pout);
        ProposalSingleVoteDataV1 input{ proposalIndex, pout.proposal.type, pout.proposal.tick, voteValue };
        QID::SetShareholderVotes_output output;
        invokeUserProcedure(QID_CONTRACT_INDEX, 65535, input, output, who, 0, false);
        EXPECT_TRUE(output);
    }

    void pass(uint64 variable, sint64 value)
    {
        uint16 idx = shPropose(QSH1, variable, value);
        EXPECT_NE((int)idx, (int)INVALID_PROPOSAL_INDEX);
        shVote(QSH1, idx, 1);
        shVote(QSH2, idx, 1);
        shVote(QSH3, idx, 1);
        endEpoch();
    }
};

TEST(ContractQidShareholders, BoundsAndClamping)
{
    ContractTestingQidShareholders t;

    // Multiplier range 5..80: 100 -> 80 and 1 -> 5, the order stays
    t.pass(3, 80); // range 1 upper
    t.pass(2, 5);  // range 1 lower
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_MULTIPLIERS), 5);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MULTIPLIERS), 80);
    EXPECT_EQ(t.info().multipliers.get(0), 80);
    EXPECT_EQ(t.info().multipliers.get(1), 75);
    EXPECT_EQ(t.info().multipliers.get(4), 5);
    EXPECT_EQ(t.info().multipliers.get(5), 5);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 80075050025005005LL);
    EXPECT_EQ(t.name("ABC").price, 800000000LL);

    // Registry in BITEDAO follows
    BITEDAO::GetRegisteredSettings_output output = t.daoRegistered();
    bool found = false;
    for (uint64 i = 0; i < output.count; i++)
    {
        BITEDAO::RegisteredSetting r = output.entries.get(i);
        if (r.contractIndex == QID_CONTRACT_INDEX && r.settingNumber == QID_SETTING_MULTIPLIERS)
        {
            found = true;
            EXPECT_EQ(r.lower, 5005005005005005LL);
            EXPECT_EQ(r.upper, 80080080080080080LL);
        }
    }
    EXPECT_TRUE(found);

    // Names per wallet: upper bound 4 moves the value 8 down; absolute limit 16
    t.pass(11, 4);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_NAMES_PER_WALLET), 4);
    t.pass(11, 17);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_NAMES_PER_WALLET), 4);

    // Absolute limits of the royalty and the commission (permille 0..100), multipliers at most 999
    t.pass(5, 101);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MAX_ROYALTY), 100);
    t.pass(7, 101);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_COMMISSION), 50);
    t.pass(3, 1000);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MULTIPLIERS), 80);

    // Two decisions of the same epoch in any order: multiplier range 5..80 moves to 300..400
    uint16 i1 = t.shPropose(QSH1, 2, 300);
    uint16 i2 = t.shPropose(QSH2, 3, 400);
    for (const id& sh : { QSH1, QSH2, QSH3 })
    {
        t.shVote(sh, i1, 1);
        t.shVote(sh, i2, 1);
    }
    t.endEpoch();
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_MULTIPLIERS), 300);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MULTIPLIERS), 400);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 300300300300300300LL);
    // ... and back to 2..20, upper first this time
    i1 = t.shPropose(QSH1, 3, 20);
    i2 = t.shPropose(QSH2, 2, 2);
    for (const id& sh : { QSH1, QSH2, QSH3 })
    {
        t.shVote(sh, i1, 1);
        t.shVote(sh, i2, 1);
    }
    t.endEpoch();
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_MULTIPLIERS), 2);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MULTIPLIERS), 20);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 20020020020020020LL);
}

// A wallet above a lowered names-per-wallet limit keeps its names, can give them away, and registers again below the limit.
TEST(ContractQidShareholders, NamesPerWalletLowered)
{
    ContractTestingQidShareholders t;
    const id a = qidUser(1), b = qidUser(2);
    for (uint64 i = 0; i < 6; i++)
        EXPECT_EQ(t.regKey(a, indexName(i)).returnCode, QID_OK);
    t.pass(11, 4); // upper bound 4: names per wallet 8 -> 4
    EXPECT_EQ(t.info().settings.get(QID_SETTING_NAMES_PER_WALLET), 4);

    EXPECT_EQ(t.namesOf(a).count, 6ULL);
    EXPECT_EQ(t.regKey(a, indexName(10)).returnCode, QID_ERROR_WALLET_FULL);
    EXPECT_EQ(t.transferKey(a, indexName(0), b), QID_OK);
    EXPECT_EQ(t.transferKey(a, indexName(1), b), QID_OK);
    EXPECT_EQ(t.regKey(a, indexName(10)).returnCode, QID_ERROR_WALLET_FULL); // 4 names: at the limit
    EXPECT_EQ(t.transferKey(a, indexName(2), b), QID_OK);
    EXPECT_EQ(t.regKey(a, indexName(10)).returnCode, QID_OK);
    EXPECT_EQ(t.namesOf(a).count, 4ULL);
    t.checkConsistency();
}

// A multiplier decision that was not valid is not applied later when the bounds change.
// A multiplier decision that does not fit the bounds waits; it is applied when the bounds allow it.
// The same value voted again is applied too.
TEST(ContractQidShareholders, MultiplierDecisionWaitsForBounds)
{
    ContractTestingQidShareholders t;
    const id member = qidUser(100);
    t.stakeInDao(member, 100000000);
    t.pass(2, 5); // multiplier lower bound 5: 8+ characters 1 -> 5
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 100075050025005005LL);

    // 8+ characters 2 is below the bound 5: passed by the DAO, not applied yet
    BITEDAO::SubmitProposal_output p = t.daoPropose(member, QID_SETTING_MULTIPLIERS, 100075050025005002LL);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().multipliers.get(5), 5);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 100075050025005005LL);

    // The lower bound goes back to 1: the waiting decision is applied
    t.pass(2, 1);
    EXPECT_EQ(t.info().multipliers.get(5), 2);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 100075050025005002LL);

    // 3 characters 120 is applied
    p = t.daoPropose(member, QID_SETTING_MULTIPLIERS, 120075050025005002LL);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().multipliers.get(0), 120);

    // Upper bound 100: clamped, and the DAO decision outside the new bounds is removed
    t.pass(3, 100);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 100075050025005002LL);
    t.pass(3, 200);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 100075050025005002LL);

    // The DAO votes the same value again: applied
    p = t.daoPropose(member, QID_SETTING_MULTIPLIERS, 120075050025005002LL);
    EXPECT_EQ(p.returnCode, BITEDAO_OK);
    EXPECT_EQ(t.daoVote(member, p.slot, p.proposalId), BITEDAO_OK);
    t.endEpoch();
    t.endEpoch();
    EXPECT_EQ(t.info().multipliers.get(0), 120);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MULTIPLIERS), 120075050025005002LL);
    t.checkConsistency();
}

// The offer duration is a setting (2 to 12 epochs, 4 at launch). A new offer never ends before the offer it replaces.
TEST(ContractQidShareholders, OfferDurationSetting)
{
    ContractTestingQidShareholders t;
    const id owner = qidUser(1), b1 = qidUser(2), b2 = qidUser(3);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_OFFER_EPOCHS), 4);
    EXPECT_EQ(t.reg(owner, "LONGNAME1").returnCode, QID_OK);

    const uint64 e = t.epoch();
    EXPECT_EQ(t.offer(b1, "LONGNAME1", 10000000LL), QID_OK);
    EXPECT_EQ(t.name("LONGNAME1").offer.lastEpoch, e + 3);

    // Upper bound 2: the duration follows down to 2 (one epoch passes)
    t.pass(13, 2);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_OFFER_EPOCHS), 2);

    // A higher offer made now would end at the end of epoch e + 2, before the old one: it keeps the old end
    EXPECT_EQ(t.offer(b2, "LONGNAME1", 20000000LL), QID_OK);
    EXPECT_EQ(t.name("LONGNAME1").offer.bidder, b2);
    EXPECT_EQ(t.name("LONGNAME1").offer.lastEpoch, e + 3);

    // Absolute limits 2 to 12 can never be passed
    t.pass(12, 1);
    t.pass(13, 13);
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_OFFER_EPOCHS), 2);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_OFFER_EPOCHS), 2);
    t.pass(13, 12);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_OFFER_EPOCHS), 12);
    t.checkConsistency();
}

// ---------------------------------------------------------------- assets bound to names

// Shares bound to a name stay in the owner's wallet, managed by QID, and move with the name.
TEST(ContractQid, AssetsBoundToName)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2), issuer = qidUser(70);
    const Asset tok{ issuer, assetNameFromString("TOKA") };
    EXPECT_EQ(t.issueQxAsset(issuer, tok.assetName, 1000000), 1000000);
    EXPECT_EQ(t.qxGive(tok, issuer, 1000, a), 1000);
    EXPECT_EQ(t.reg(a, "ALICE").returnCode, QID_OK);

    // Management rights must be with QID first
    EXPECT_EQ(t.bind(a, "ALICE", tok, 100), QID_ERROR_NOT_ENOUGH_FREE_ASSETS);
    EXPECT_EQ(t.toQid(tok, a, 600), 600);
    EXPECT_EQ(t.bind(qidUser(2), "ALICE", tok, 100), QID_ERROR_NOT_OWNER);
    EXPECT_EQ(t.bind(a, "NOBODY", tok, 100), QID_ERROR_NOT_REGISTERED);
    EXPECT_EQ(t.bind(a, "ALICE", tok, 0), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.bind(a, "ALICE", Asset{ NULL_ID, 0 }, 1), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(t.bind(a, "ALICE", tok, 100, ACTION_FEE - 1), QID_ERROR_INSUFFICIENT_FUNDS);
    EXPECT_EQ(t.bind(a, "ALICE", tok, 601), QID_ERROR_NOT_ENOUGH_FREE_ASSETS);
    EXPECT_EQ(t.bind(a, "ALICE", tok, 400), QID_OK);
    EXPECT_EQ(t.bind(a, "ALICE", tok, 100), QID_OK); // added to the same entry
    EXPECT_EQ(t.bind(a, "ALICE", tok, 101), QID_ERROR_NOT_ENOUGH_FREE_ASSETS);

    QID::GetNameAssets_output na = t.nameAssets("ALICE");
    EXPECT_EQ(na.count, 1ULL);
    EXPECT_EQ(na.assets.get(0).amount, 500);
    EXPECT_EQ(na.assets.get(0).asset.assetName, tok.assetName);
    QID::GetFreeAssets_output fa = t.freeAssets(a, tok);
    EXPECT_EQ(fa.managed, 600);
    EXPECT_EQ(fa.bound, 500);
    EXPECT_EQ(fa.free, 100);
    EXPECT_EQ(t.name("ALICE").assetCount, 1ULL);
    EXPECT_EQ(t.info().bindingCount, 1ULL);
    t.checkConsistency();

    // Transfer: the bound shares move to b, still managed by QID and bound to the name
    EXPECT_EQ(t.transfer(a, "ALICE", b), QID_OK);
    EXPECT_EQ(t.sharesUnder(tok, a, QID_CONTRACT_INDEX), 100);
    EXPECT_EQ(t.sharesUnder(tok, b, QID_CONTRACT_INDEX), 500);
    EXPECT_EQ(t.nameAssets("ALICE").assets.get(0).amount, 500);
    EXPECT_EQ(t.freeAssets(b, tok).free, 0);
    EXPECT_EQ(t.freeAssets(a, tok).free, 100);
    t.checkConsistency();

    // a moves its free shares back to QX with the common procedure (QX fee paid by a); refused means
    // nothing moved and everything refunded
    sint64 before = getBalance(a);
    EXPECT_EQ(t.moveOut(a, tok, 101), 0);                          // more than free
    EXPECT_EQ(t.moveOut(a, tok, 100, QX_CONTRACT_INDEX, 99), 0);   // QX fee not paid
    EXPECT_EQ(t.moveOut(a, tok, 100, QID_CONTRACT_INDEX), 0);      // not to QID itself
    EXPECT_EQ(t.moveOut(a, tok, 100, 65536 + QX_CONTRACT_INDEX), 0); // index above 16 bits is not cut to QX
    EXPECT_EQ(t.moveOut(a, tok, 0), 0);
    EXPECT_EQ(getBalance(a) - before, 100 + 99 + 100 + 100 + 100); // helpers gave the rewards, all refunded
    EXPECT_EQ(t.moveOut(a, tok, 100), 100);
    EXPECT_EQ(t.sharesUnder(tok, a, QX_CONTRACT_INDEX), 500);
    EXPECT_EQ(t.sharesUnder(tok, a, QID_CONTRACT_INDEX), 0);

    // Not while the name is for sale
    EXPECT_EQ(t.setSalePrice(b, "ALICE", 5000000000LL), QID_OK);
    EXPECT_EQ(t.unbind(b, "ALICE", tok, 100), QID_ERROR_FOR_SALE);
    EXPECT_EQ(t.setSalePrice(b, "ALICE", 0), QID_OK);

    // Bound shares cannot leave QID
    EXPECT_EQ(t.moveOut(b, tok, 1), 0);

    // Unbind: action fee, the shares stay managed by QID as free shares of b
    EXPECT_EQ(t.unbind(a, "ALICE", tok, 100), QID_ERROR_NOT_OWNER);
    EXPECT_EQ(t.unbind(b, "ALICE", tok, 501), QID_ERROR_NOT_BOUND);
    EXPECT_EQ(t.unbind(b, "ALICE", Asset{ issuer, assetNameFromString("OTHER") }, 1), QID_ERROR_NOT_BOUND);
    before = getBalance(b);
    EXPECT_EQ(t.unbind(b, "ALICE", tok, 200, ACTION_FEE - 1), QID_ERROR_INSUFFICIENT_FUNDS);
    EXPECT_EQ(getBalance(b) - before, ACTION_FEE - 1); // refunded
    before = getBalance(b);
    const uint64 burnedBefore = t.info().totalBurned;
    EXPECT_EQ(t.unbind(b, "ALICE", tok, 200, ACTION_FEE + 50), QID_OK); // the rest is refunded
    EXPECT_EQ(getBalance(b) - before, 50);
    EXPECT_EQ(t.info().totalBurned - burnedBefore, (uint64)ACTION_FEE); // burned at once
    EXPECT_EQ(t.sharesUnder(tok, b, QID_CONTRACT_INDEX), 500);
    EXPECT_EQ(t.freeAssets(b, tok).free, 200);
    EXPECT_EQ(t.nameAssets("ALICE").assets.get(0).amount, 300);

    // Free shares can be bound again, to the same or another name of b
    EXPECT_EQ(t.reg(b, "BOBBY").returnCode, QID_OK);
    EXPECT_EQ(t.bind(b, "BOBBY", tok, 200), QID_OK);
    EXPECT_EQ(t.freeAssets(b, tok).free, 0);
    EXPECT_EQ(t.unbind(b, "BOBBY", tok, 200), QID_OK);
    EXPECT_EQ(t.unbind(b, "ALICE", tok, 300), QID_OK); // the last shares remove the entry
    EXPECT_EQ(t.nameAssets("ALICE").count, 0ULL);
    EXPECT_EQ(t.info().bindingCount, 0ULL);

    // Everything free now: b moves it to QX
    EXPECT_EQ(t.moveOut(b, tok, 500), 500);
    EXPECT_EQ(t.sharesUnder(tok, b, QX_CONTRACT_INDEX), 500);
    EXPECT_EQ(t.sharesUnder(tok, b, QID_CONTRACT_INDEX), 0);
    t.checkConsistency();
}

// The buyer and the bidder send the unbindCount they read: if assets were unbound since, the purchase
// or offer is refused and refunded (the seller cannot take the name off sale, unbind and list it again,
// or unbind just before an offer arrives).
TEST(ContractQid, UnbindCountProtectsBuyerAndBidder)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2), c = qidUser(3), issuer = qidUser(70);
    const Asset tok{ issuer, assetNameFromString("TOKA") };
    EXPECT_EQ(t.issueQxAsset(issuer, tok.assetName, 1000000), 1000000);
    EXPECT_EQ(t.qxGive(tok, issuer, 1000, a), 1000);
    EXPECT_EQ(t.reg(a, "CHEST").returnCode, QID_OK);
    EXPECT_EQ(t.toQid(tok, a, 1000), 1000);
    EXPECT_EQ(t.bind(a, "CHEST", tok, 1000), QID_OK);
    EXPECT_EQ(t.name("CHEST").record.unbindCount, 0ULL);
    const sint64 price = 5000000000LL;

    // Sale: b reads unbindCount 0; a takes the name off sale, unbinds and lists it again at the same price
    EXPECT_EQ(t.setSalePrice(a, "CHEST", price), QID_OK);
    const uint64 seenByB = t.name("CHEST").record.unbindCount;
    EXPECT_EQ(t.setSalePrice(a, "CHEST", 0), QID_OK);
    EXPECT_EQ(t.unbind(a, "CHEST", tok, 1000), QID_OK);
    EXPECT_EQ(t.name("CHEST").record.unbindCount, 1ULL);
    EXPECT_EQ(t.nameAssets("CHEST").unbindCount, 1ULL); // the same value, read with the asset list
    EXPECT_EQ(t.setSalePrice(a, "CHEST", price), QID_OK);
    sint64 before = getBalance(b);
    EXPECT_EQ(t.buy(b, "CHEST", price, price, (sint64)seenByB), QID_ERROR_ASSETS_CHANGED);
    EXPECT_EQ(getBalance(b) - before, price); // refunded
    EXPECT_EQ(t.name("CHEST").record.owner, a);

    // Offer: c reads unbindCount 1; a binds again and unbinds before the offer arrives
    const uint64 seenByC = t.name("CHEST").record.unbindCount;
    EXPECT_EQ(t.setSalePrice(a, "CHEST", 0), QID_OK);
    EXPECT_EQ(t.bind(a, "CHEST", tok, 1000), QID_OK);
    EXPECT_EQ(t.unbind(a, "CHEST", tok, 1000), QID_OK);
    before = getBalance(c);
    EXPECT_EQ(t.offer(c, "CHEST", price, (sint64)seenByC), QID_ERROR_ASSETS_CHANGED);
    EXPECT_EQ(getBalance(c) - before, price + ACTION_FEE); // refunded
    EXPECT_EQ(t.name("CHEST").offer.amount, 0);

    // Binding does not change the counter: offers and purchases with the current value work
    EXPECT_EQ(t.bind(a, "CHEST", tok, 500), QID_OK);
    EXPECT_EQ(t.name("CHEST").record.unbindCount, 2ULL);
    EXPECT_EQ(t.offer(c, "CHEST", price, 2), QID_OK);
    EXPECT_EQ(t.setSalePrice(a, "CHEST", price), QID_OK);
    EXPECT_EQ(t.buy(b, "CHEST", price, price, 2), QID_OK);
    EXPECT_EQ(t.name("CHEST").record.owner, b);
    EXPECT_EQ(t.name("CHEST").record.unbindCount, 2ULL); // kept with the name

    EXPECT_EQ(t.nameAssets("CHEST").assets.get(0).amount, 500);

    // Through another wallet: b moves the name to d, d unbinds and lists it again; a's old value is refused
    const id d = qidUser(4);
    const uint64 seenByA = t.nameAssets("CHEST").unbindCount;
    EXPECT_EQ(t.transfer(b, "CHEST", d), QID_OK);
    EXPECT_EQ(t.unbind(d, "CHEST", tok, 500), QID_OK);
    EXPECT_EQ(t.setSalePrice(d, "CHEST", price), QID_OK);
    EXPECT_EQ(t.buy(a, "CHEST", price, price, (sint64)seenByA), QID_ERROR_ASSETS_CHANGED);
    EXPECT_EQ(t.name("CHEST").record.owner, d);
    EXPECT_EQ(t.nameAssets("CHEST").count, 0ULL);
    t.checkConsistency();
}

// Contract shares can be bound like tokens: they move with the name and the dividends go to the new owner.
TEST(ContractQid, ContractSharesBoundToName)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2);
    std::vector<std::pair<m256i, unsigned int>> shares{ { a, 676 } };
    issueContractShares(QID_CONTRACT_INDEX, shares);
    const Asset qidShare{ NULL_ID, assetNameFromString("QID") };

    EXPECT_EQ(t.reg(a, "ALICE").returnCode, QID_OK);
    EXPECT_EQ(t.toQid(qidShare, a, 300), 300);
    EXPECT_EQ(t.bind(a, "ALICE", qidShare, 300), QID_OK);
    EXPECT_EQ(t.transfer(a, "ALICE", b), QID_OK);
    EXPECT_EQ(t.sharesUnder(qidShare, b, QID_CONTRACT_INDEX), 300);
    EXPECT_EQ(t.sharesUnder(qidShare, a, QX_CONTRACT_INDEX), 376);
    EXPECT_EQ(t.nameAssets("ALICE").assets.get(0).amount, 300);
    t.checkConsistency();

    // Dividends follow the owner of the shares: the same amount per share for b (300) and a (376)
    const sint64 aBefore = getBalance(a), bBefore = getBalance(b);
    t.endEpochQidOnly();
    const sint64 perShare = (getBalance(b) - bBefore) / 300;
    EXPECT_GT(perShare, 0);
    EXPECT_EQ(getBalance(b) - bBefore, perShare * 300);
    EXPECT_EQ(getBalance(a) - aBefore, perShare * 376);
    t.checkConsistency();
}

// At most 8 assets per name. Adding keeps the offer; taking away refunds it. Sales move the assets.
TEST(ContractQid, AssetLimitOffersAndSales)
{
    ContractTestingQid t;
    const id a = qidUser(1), bidder = qidUser(2), buyer = qidUser(3), issuer = qidUser(70);
    EXPECT_EQ(t.reg(a, "ALICE").returnCode, QID_OK);
    const char* names[9] = { "TOKA", "TOKB", "TOKC", "TOKD", "TOKE", "TOKF", "TOKG", "TOKH", "TOKI" };
    Asset assets[9];
    for (int i = 0; i < 9; i++)
    {
        assets[i] = Asset{ issuer, assetNameFromString(names[i]) };
        EXPECT_EQ(t.issueQxAsset(issuer, assets[i].assetName, 1000), 1000);
        EXPECT_EQ(t.qxGive(assets[i], issuer, 10, a), 10);
        EXPECT_EQ(t.toQid(assets[i], a, 10), 10);
    }
    for (int i = 0; i < 8; i++)
        EXPECT_EQ(t.bind(a, "ALICE", assets[i], 5), QID_OK);
    EXPECT_EQ(t.bind(a, "ALICE", assets[8], 5), QID_ERROR_TOO_MANY_ASSETS);
    EXPECT_EQ(t.bind(a, "ALICE", assets[0], 5), QID_OK); // more of an asset already bound is fine
    EXPECT_EQ(t.nameAssets("ALICE").count, 8ULL);

    // An offer stays when assets are added and is refunded when assets are taken away
    EXPECT_EQ(t.offer(bidder, "ALICE", 1000000000LL), QID_OK);
    EXPECT_EQ(t.bind(a, "ALICE", assets[1], 5), QID_OK);
    EXPECT_EQ(t.name("ALICE").offer.bidder, bidder);
    const sint64 bidderBefore = getBalance(bidder);
    EXPECT_EQ(t.unbind(a, "ALICE", assets[1], 1), QID_OK);
    EXPECT_EQ(getBalance(bidder) - bidderBefore, 1000000000LL);
    EXPECT_EQ(t.name("ALICE").offer.amount, 0);
    EXPECT_EQ(t.info().offerEscrow, 0ULL);

    // Accepting an offer moves the assets to the bidder
    EXPECT_EQ(t.offer(bidder, "ALICE", 1000000000LL), QID_OK);
    EXPECT_EQ(t.acceptOffer(a, "ALICE"), QID_OK);
    EXPECT_EQ(t.name("ALICE").record.owner, bidder);
    EXPECT_EQ(t.sharesUnder(assets[0], bidder, QID_CONTRACT_INDEX), 10);
    EXPECT_EQ(t.sharesUnder(assets[1], bidder, QID_CONTRACT_INDEX), 9);
    EXPECT_EQ(t.sharesUnder(assets[0], a, QID_CONTRACT_INDEX), 0);
    t.checkConsistency();

    // Buying moves them again
    EXPECT_EQ(t.setSalePrice(bidder, "ALICE", 2000000000LL), QID_OK);
    EXPECT_EQ(t.buy(buyer, "ALICE", 2000000000LL, 2000000000LL), QID_OK);
    EXPECT_EQ(t.sharesUnder(assets[7], buyer, QID_CONTRACT_INDEX), 5);
    EXPECT_EQ(t.sharesUnder(assets[7], bidder, QID_CONTRACT_INDEX), 0);
    EXPECT_EQ(t.nameAssets("ALICE").count, 8ULL);
    t.checkConsistency();
}

// ---------------------------------------------------------------- messages

static std::vector<uint8> bytesOf(const std::string& text)
{
    return std::vector<uint8>(text.begin(), text.end());
}

TEST(ContractQid, Messages)
{
    ContractTestingQid t;
    const id a = qidUser(1), b = qidUser(2), c = qidUser(3), d = qidUser(4);
    EXPECT_EQ(t.reg(a, "ALICE").returnCode, QID_OK);
    EXPECT_EQ(t.reg(a, "ALICE2").returnCode, QID_OK);
    EXPECT_EQ(t.reg(b, "BOBBY").returnCode, QID_OK);
    EXPECT_EQ(t.name("BOBBY").messagePrice, 100); // DAO minimum

    // 5 bytes at 100 QU: fee 500, 10 percent (50) burned, 450 to the owner of BOBBY
    const sint64 bBefore = getBalance(b), aBefore = getBalance(a);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "Hello", 700), QID_OK);
    EXPECT_EQ(getBalance(b) - bBefore, 450);
    EXPECT_EQ(getBalance(a) - aBefore, 200); // helper gave 700, 500 spent
    EXPECT_EQ(t.info().totalMessages, 1ULL);
    EXPECT_EQ(t.info().totalMessageFees, 500ULL);
    EXPECT_EQ(t.info().totalMessageBurned, 50ULL);
    EXPECT_EQ(getBalance(QID_SELF), 1250000000LL); // only the registrations: message fees do not stay in QID

    // Refused and refunded
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "Hello", 499), QID_ERROR_INSUFFICIENT_FUNDS);
    EXPECT_EQ(t.sendMessage(c, "ALICE", "BOBBY", "Hi", 1000), QID_ERROR_NOT_OWNER);
    EXPECT_EQ(t.sendMessage(a, "NOBODY", "BOBBY", "Hi", 1000), QID_ERROR_NOT_REGISTERED);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "NOBODY", "Hi", 1000), QID_ERROR_NOT_REGISTERED);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "ALICE2", "Hi", 1000), QID_ERROR_INVALID_INPUT); // own name
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "", 1000), QID_ERROR_MESSAGE_LENGTH);
    std::vector<uint8> gap = bytesOf("Hi");
    gap.push_back(0);
    gap.push_back('x');
    EXPECT_EQ(t.sendMessageBytes(a, "ALICE", "BOBBY", gap, 1000), QID_ERROR_MESSAGE_LENGTH); // bytes after the end
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", std::string(257, 'x'), 1000000), QID_ERROR_MESSAGE_LENGTH);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", std::string(256, 'x'), 25600), QID_OK);
    EXPECT_EQ(t.info().totalMessages, 2ULL);

    // The owner sets the price: not below the DAO minimum, not above 1,000,000 per byte
    EXPECT_EQ(t.setMessagePrice(a, "BOBBY", 1000), QID_ERROR_NOT_OWNER);
    EXPECT_EQ(t.setMessagePrice(b, "BOBBY", 99), QID_ERROR_MESSAGE_PRICE);
    EXPECT_EQ(t.setMessagePrice(b, "BOBBY", 1000001), QID_ERROR_MESSAGE_PRICE);
    EXPECT_EQ(t.setMessagePrice(b, "BOBBY", 0), QID_ERROR_NO_CHANGE);
    EXPECT_EQ(t.setMessagePrice(b, "BOBBY", 1000), QID_OK);
    EXPECT_EQ(t.setMessagePrice(b, "BOBBY", 1000), QID_ERROR_NO_CHANGE);
    EXPECT_EQ(t.name("BOBBY").messagePrice, 1000);

    // Bytes are counted as they are: "\xC4\x9F\xC3\xBC" (two 2-byte letters) is 4 bytes
    const sint64 b2 = getBalance(b);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "\xC4\x9F\xC3\xBC", 3999), QID_ERROR_INSUFFICIENT_FUNDS);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "\xC4\x9F\xC3\xBC", 4000), QID_OK);
    EXPECT_EQ(getBalance(b) - b2, 3600);

    // The price stays with the name; the new owner gets the payments
    EXPECT_EQ(t.transfer(b, "BOBBY", d), QID_OK);
    EXPECT_EQ(t.name("BOBBY").messagePrice, 1000);
    const sint64 dBefore = getBalance(d);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "Hi", 2000), QID_OK);
    EXPECT_EQ(getBalance(d) - dBefore, 1800);
    EXPECT_EQ(t.setMessagePrice(d, "BOBBY", 0), QID_OK); // back to the minimum
    EXPECT_EQ(t.name("BOBBY").messagePrice, 100);
    t.checkConsistency();
}

// Message settings: limits 10 to 1,000,000 per byte, 0 to 100 percent burned, 16 to 512 bytes.
TEST(ContractQidShareholders, MessageSettingsBounds)
{
    ContractTestingQidShareholders t;
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_MIN_PRICE), 100);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_BURN), 10);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_MAX_BYTES), 256);

    t.pass(14, 9);       // below the limit 10: ignored
    t.pass(14, 10);
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_MESSAGE_MIN_PRICE), 10);
    t.pass(15, 1000001); // above the limit: ignored
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MESSAGE_MIN_PRICE), 100000);
    t.pass(15, 50);      // the value follows down to 50
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_MIN_PRICE), 50);

    t.pass(17, 101);     // above 100 percent: ignored
    t.pass(16, 60);      // lower bound above the upper bound moves both, the value follows
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_MESSAGE_BURN), 60);
    EXPECT_EQ(t.info().upperBounds.get(QID_SETTING_MESSAGE_BURN), 60);
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_BURN), 60);

    t.pass(19, 513);     // above 512: ignored
    t.pass(18, 15);      // below 16: ignored
    t.pass(19, 128);     // the value follows down to 128
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_MAX_BYTES), 128);
    EXPECT_EQ(t.info().lowerBounds.get(QID_SETTING_MESSAGE_MAX_BYTES), 128);
}

// Message edges: a full 512-byte text with no 0 byte at the end, 0 and 100 percent burned, contracts cannot send.
TEST(ContractQidShareholders, MessageEdges)
{
    ContractTestingQidShareholders t;
    const id a = qidUser(1), b = qidUser(2);
    EXPECT_EQ(t.reg(a, "ALICE").returnCode, QID_OK);
    EXPECT_EQ(t.reg(b, "BOBBY").returnCode, QID_OK);

    t.pass(18, 512); // lower bound 512: the value follows up
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_MAX_BYTES), 512);
    sint64 bBefore = getBalance(b);
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", std::string(512, 'x'), 51200), QID_OK);
    EXPECT_EQ(getBalance(b) - bBefore, 51200 - 5120); // 10 percent burned

    t.pass(16, 0);   // lower bound 0
    t.pass(17, 0);   // upper bound 0: nothing burned
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_BURN), 0);
    bBefore = getBalance(b);
    uint64 burned = t.info().totalMessageBurned;
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "Hello", 500), QID_OK);
    EXPECT_EQ(getBalance(b) - bBefore, 500);
    EXPECT_EQ(t.info().totalMessageBurned, burned);

    t.pass(17, 100); // upper bound 100
    t.pass(16, 100); // lower bound 100: everything burned
    EXPECT_EQ(t.info().settings.get(QID_SETTING_MESSAGE_BURN), 100);
    bBefore = getBalance(b);
    burned = t.info().totalMessageBurned;
    EXPECT_EQ(t.sendMessage(a, "ALICE", "BOBBY", "Hello", 500), QID_OK);
    EXPECT_EQ(getBalance(b) - bBefore, 0);
    EXPECT_EQ(t.info().totalMessageBurned - burned, 500ULL);

    // A contract cannot send a message (refunded)
    const id contract(QX_CONTRACT_INDEX, 0, 0, 0);
    const sint64 cBefore = getBalance(contract);
    EXPECT_EQ(t.sendMessage(contract, "ALICE", "BOBBY", "Hi", 1000), QID_ERROR_INVALID_INPUT);
    EXPECT_EQ(getBalance(contract) - cBefore, 1000);
    t.checkConsistency();
}

// ---------------------------------------------------------------- capacity and paging

TEST(ContractQid, FullCapacity)
{
    ContractTestingQid t;

    // 196,608 names in 24,576 wallets of 8 names
    const uint64 perWallet = 8;
    for (uint64 i = 0; i < QID_MAX_NAMES; i++)
    {
        ASSERT_EQ(t.regKey(qidUser(10000 + i / perWallet), indexName(i), BASE).returnCode, QID_OK);
    }
    EXPECT_EQ(t.info().nameCount, QID_MAX_NAMES);
    EXPECT_EQ(t.info().walletCount, QID_MAX_NAMES / perWallet);
    EXPECT_EQ(t.regKey(qidUser(1), indexName(QID_MAX_NAMES), BASE).returnCode, QID_ERROR_CAPACITY_FULL);
    EXPECT_EQ(t.namesOf(qidUser(10000 + 77)).count, perWallet);

    // 49,152 offers by different bidders
    for (uint64 i = 0; i < QID_MAX_SIDE_ENTRIES; i++)
    {
        ASSERT_EQ(t.offerKey(qidUser(500000 + i), indexName(i), 10000000LL), QID_OK);
    }
    EXPECT_EQ(t.offerKey(qidUser(1), indexName(QID_MAX_SIDE_ENTRIES), 10000000LL), QID_ERROR_CAPACITY_FULL);
    // A higher offer on a name that already has one still works
    EXPECT_EQ(t.offerKey(qidUser(2), indexName(5), 20000000LL), QID_OK);

    // 49,152 names for sale
    for (uint64 i = 0; i < QID_MAX_SIDE_ENTRIES; i++)
    {
        const id owner = qidUser(10000 + i / perWallet);
        ASSERT_EQ(t.setSalePriceKey(owner, indexName(i), 100000000LL + (sint64)i), QID_OK);
    }
    const uint64 next = QID_MAX_SIDE_ENTRIES;
    const id nextOwner = qidUser(10000 + next / perWallet);
    EXPECT_EQ(t.setSalePriceKey(nextOwner, indexName(next), 100000000LL), QID_ERROR_CAPACITY_FULL);
    // Changing an existing entry still works
    EXPECT_EQ(t.setSalePriceKey(qidUser(10000), indexName(0), 5), QID_OK);
    EXPECT_EQ(t.info().listingCount, QID_MAX_SIDE_ENTRIES);

    // 49,152 names with their own message price
    for (uint64 i = 0; i < QID_MAX_SIDE_ENTRIES; i++)
    {
        ASSERT_EQ(t.setMessagePriceKey(qidUser(10000 + i / perWallet), indexName(i), 200), QID_OK);
    }
    EXPECT_EQ(t.setMessagePriceKey(nextOwner, indexName(next), 200), QID_ERROR_CAPACITY_FULL);
    EXPECT_EQ(t.setMessagePriceKey(qidUser(10000), indexName(0), 300), QID_OK); // changing one still works
    EXPECT_EQ(t.info().messagePriceCount, QID_MAX_SIDE_ENTRIES);

    // 24,576 bound tokens in total: one share of a token on each of the first 24,576 names
    const id issuer = qidUser(70);
    const Asset tok{ issuer, assetNameFromString("TOKA") };
    EXPECT_EQ(t.issueQxAsset(issuer, tok.assetName, 1000000), 1000000);
    const uint64 bindWallets = QID_MAX_BINDINGS / perWallet;
    for (uint64 w = 0; w <= bindWallets; w++)
    {
        ASSERT_EQ(t.qxGive(tok, issuer, (sint64)perWallet + 1, qidUser(10000 + w)), (sint64)perWallet + 1);
        ASSERT_EQ(t.toQid(tok, qidUser(10000 + w), (sint64)perWallet + 1), (sint64)perWallet + 1);
    }
    for (uint64 i = 0; i < QID_MAX_BINDINGS; i++)
    {
        ASSERT_EQ(t.bindKey(qidUser(10000 + i / perWallet), indexName(i), tok, 1), QID_OK);
    }
    EXPECT_EQ(t.info().bindingCount, QID_MAX_BINDINGS);
    EXPECT_EQ(t.bindKey(qidUser(10000 + bindWallets), indexName(QID_MAX_BINDINGS), tok, 1), QID_ERROR_CAPACITY_FULL);
    EXPECT_EQ(t.bindKey(qidUser(10000), indexName(0), tok, 1), QID_OK); // more of a token already bound still works
    EXPECT_EQ(t.info().bindingCount, QID_MAX_BINDINGS);

    // Paging over all listings and offers
    uint64 listed = 0, offered = 0;
    sint64 page = NULL_INDEX;
    do
    {
        QID::GetListings_output l = t.listings(page);
        listed += l.count;
        page = l.nextIndex;
    } while (page != NULL_INDEX);
    do
    {
        QID::GetOffers_output o = t.offers(page);
        offered += o.count;
        page = o.nextIndex;
    } while (page != NULL_INDEX);
    EXPECT_EQ(listed, QID_MAX_SIDE_ENTRIES);
    EXPECT_EQ(offered, QID_MAX_SIDE_ENTRIES);

    // Paging over all names
    uint64 seen = 0;
    sint64 after = NULL_INDEX;
    do
    {
        QID::GetNames_output page = t.names(after);
        seen += page.count;
        after = page.nextIndex;
    } while (after != NULL_INDEX);
    EXPECT_EQ(seen, QID_MAX_NAMES);
    t.checkConsistency();

    // All offers expire after the offer duration (4 epochs at launch) and are refunded
    for (int i = 0; i < 3; i++)
        t.endEpoch();
    EXPECT_EQ(t.info().offerCount, QID_MAX_SIDE_ENTRIES);
    t.endEpoch();
    EXPECT_EQ(t.info().offerCount, 0ULL);
    EXPECT_EQ(t.info().offerEscrow, 0ULL);
    EXPECT_EQ(getBalance(qidUser(500000 + 123)), 10000000LL);
    EXPECT_EQ(getBalance(qidUser(2)), 20000000LL);
    t.checkConsistency();
}

// ---------------------------------------------------------------- transaction and function formats
// Pins the byte layout documented for wallets, sites and qubic-cli. A change here must update the documentation.

TEST(ContractQid, InterfaceLayout)
{
    EXPECT_EQ(sizeof(QID::NameKey), 16);
    EXPECT_EQ(qn("ABC").lo, 4407873ULL); // 'A' + 'B' * 256 + 'C' * 65536, same as the asset name "ABC"

    // Procedures
    EXPECT_EQ(sizeof(QID::RegisterName_input), 24);
    EXPECT_EQ(offsetof(QID::RegisterName_input, royaltyPermille), 16);
    EXPECT_EQ(sizeof(QID::RegisterName_output), 24);
    EXPECT_EQ(offsetof(QID::RegisterName_output, nameId), 8);
    EXPECT_EQ(offsetof(QID::RegisterName_output, returnCode), 16);
    EXPECT_EQ(sizeof(QID::TransferName_input), 48);
    EXPECT_EQ(offsetof(QID::TransferName_input, newOwner), 16);
    EXPECT_EQ(sizeof(QID::SetSalePrice_input), 24);
    EXPECT_EQ(sizeof(QID::BuyName_input), 32);
    EXPECT_EQ(offsetof(QID::BuyName_input, unbindCount), 24);
    EXPECT_EQ(sizeof(QID::MakeOffer_input), 24);
    EXPECT_EQ(offsetof(QID::MakeOffer_input, unbindCount), 16);
    EXPECT_EQ(sizeof(QID::CancelOffer_input), 16);
    EXPECT_EQ(sizeof(QID::AcceptOffer_input), 16);
    EXPECT_EQ(sizeof(QID::TransferName_output), 1);
    EXPECT_EQ(sizeof(QID::AssetBinding), 48);
    EXPECT_EQ(offsetof(QID::AssetBinding, amount), 40);
    EXPECT_EQ(sizeof(QID::BindAsset_input), 64);
    EXPECT_EQ(offsetof(QID::BindAsset_input, asset), 16);
    EXPECT_EQ(offsetof(QID::BindAsset_input, amount), 56);
    EXPECT_EQ(sizeof(QID::UnbindAsset_input), 64);
    EXPECT_EQ(sizeof(QID::TransferShareManagementRights_input), sizeof(QX::TransferShareManagementRights_input)); // same layout as QX
    EXPECT_EQ(offsetof(QID::TransferShareManagementRights_input, numberOfShares), 40);
    EXPECT_EQ(offsetof(QID::TransferShareManagementRights_input, newManagingContractIndex), 48);
    EXPECT_EQ(sizeof(QID::TransferShareManagementRights_output), sizeof(QX::TransferShareManagementRights_output));
    EXPECT_EQ(sizeof(QID::SetMessagePrice_input), 24);
    EXPECT_EQ(offsetof(QID::SetMessagePrice_input, price), 16);
    EXPECT_EQ(sizeof(QID::SendMessage_input), 544);
    EXPECT_EQ(offsetof(QID::SendMessage_input, to), 16);
    EXPECT_EQ(offsetof(QID::SendMessage_input, text), 32);

    // Functions
    EXPECT_EQ(sizeof(QID::NameRecord), 80);
    EXPECT_EQ(offsetof(QID::NameRecord, creator), 32);
    EXPECT_EQ(offsetof(QID::NameRecord, royaltyPermille), 64);
    EXPECT_EQ(offsetof(QID::NameRecord, nameId), 68);
    EXPECT_EQ(offsetof(QID::NameRecord, unbindCount), 72);
    EXPECT_EQ(sizeof(QID::Offer), 48);
    EXPECT_EQ(offsetof(QID::Offer, amount), 32);
    EXPECT_EQ(offsetof(QID::Offer, lastEpoch), 40);
    EXPECT_EQ(sizeof(QID::GetInfo_output), 584);
    EXPECT_EQ(offsetof(QID::GetInfo_output, multipliers), 128);
    EXPECT_EQ(offsetof(QID::GetInfo_output, lowerBounds), 192);
    EXPECT_EQ(offsetof(QID::GetInfo_output, upperBounds), 320);
    EXPECT_EQ(offsetof(QID::GetInfo_output, nameCount), 448);
    EXPECT_EQ(offsetof(QID::GetInfo_output, offerEscrow), 480);
    EXPECT_EQ(offsetof(QID::GetInfo_output, totalBurned), 528);
    EXPECT_EQ(offsetof(QID::GetInfo_output, bindingCount), 536);
    EXPECT_EQ(offsetof(QID::GetInfo_output, totalMessageBurned), 568);
    EXPECT_EQ(offsetof(QID::GetInfo_output, maxNames), 576);
    EXPECT_EQ(sizeof(QID::GetName_input), 48);
    EXPECT_EQ(sizeof(QID::GetName_output), 184);
    EXPECT_EQ(offsetof(QID::GetName_output, offer), 80);
    EXPECT_EQ(offsetof(QID::GetName_output, salePrice), 128);
    EXPECT_EQ(offsetof(QID::GetName_output, price), 136);
    EXPECT_EQ(offsetof(QID::GetName_output, messagePrice), 144);
    EXPECT_EQ(offsetof(QID::GetName_output, assetCount), 152);
    EXPECT_EQ(offsetof(QID::GetName_output, status), 160);
    EXPECT_EQ(offsetof(QID::GetName_output, length), 168);
    EXPECT_EQ(offsetof(QID::GetName_output, registerCode), 176);
    EXPECT_EQ(sizeof(QID::GetNameAssets_output), 400);
    EXPECT_EQ(offsetof(QID::GetNameAssets_output, count), 384);
    EXPECT_EQ(offsetof(QID::GetNameAssets_output, unbindCount), 392);
    EXPECT_EQ(sizeof(QID::GetFreeAssets_input), 72);
    EXPECT_EQ(sizeof(QID::GetFreeAssets_output), 24);
    EXPECT_EQ(sizeof(QID::GetNameById_input), 8);
    EXPECT_EQ(sizeof(QID::GetNameById_output), 104);
    EXPECT_EQ(offsetof(QID::GetNameById_output, record), 16);
    EXPECT_EQ(offsetof(QID::GetNameById_output, exists), 96);
    EXPECT_EQ(sizeof(QID::GetNamesOf_output), 328);
    EXPECT_EQ(offsetof(QID::GetNamesOf_output, nameIds), 256);
    EXPECT_EQ(offsetof(QID::GetNamesOf_output, count), 320);
    EXPECT_EQ(sizeof(QID::NameView), 96);
    EXPECT_EQ(sizeof(QID::ListingView), 64);
    EXPECT_EQ(offsetof(QID::ListingView, price), 48);
    EXPECT_EQ(offsetof(QID::ListingView, nameId), 56);
    EXPECT_EQ(sizeof(QID::OfferView), 72);
    EXPECT_EQ(offsetof(QID::OfferView, nameId), 64);
    EXPECT_EQ(sizeof(QID::GetNames_output), 6160);
    EXPECT_EQ(offsetof(QID::GetNames_output, count), 6144);
    EXPECT_EQ(sizeof(QID::GetListings_output), 4112);
    EXPECT_EQ(offsetof(QID::GetListings_output, count), 4096);
    EXPECT_EQ(sizeof(QID::GetOffers_output), 4624);

    // Log messages (only bytes before _terminator are logged)
    EXPECT_EQ(offsetof(QID::NameLogger, name), 8);
    EXPECT_EQ(offsetof(QID::NameLogger, who), 24);
    EXPECT_EQ(offsetof(QID::NameLogger, other), 56);
    EXPECT_EQ(offsetof(QID::NameLogger, amount), 88);
    EXPECT_EQ(offsetof(QID::NameLogger, extra), 96);
    EXPECT_EQ(offsetof(QID::NameLogger, _terminator), 104);
    EXPECT_EQ(offsetof(QID::SaleLogger, seller), 24);
    EXPECT_EQ(offsetof(QID::SaleLogger, buyer), 56);
    EXPECT_EQ(offsetof(QID::SaleLogger, price), 88);
    EXPECT_EQ(offsetof(QID::SaleLogger, commission), 96);
    EXPECT_EQ(offsetof(QID::SaleLogger, royalty), 104);
    EXPECT_EQ(offsetof(QID::SaleLogger, _terminator), 112);
    EXPECT_EQ(offsetof(QID::DistributionLogger, revenue), 8);
    EXPECT_EQ(offsetof(QID::DistributionLogger, toShareholders), 16);
    EXPECT_EQ(offsetof(QID::DistributionLogger, toDao), 24);
    EXPECT_EQ(offsetof(QID::DistributionLogger, burned), 32);
    EXPECT_EQ(offsetof(QID::DistributionLogger, _terminator), 40);
    EXPECT_EQ(offsetof(QID::AssetLogger, name), 8);
    EXPECT_EQ(offsetof(QID::AssetLogger, owner), 24);
    EXPECT_EQ(offsetof(QID::AssetLogger, issuer), 56);
    EXPECT_EQ(offsetof(QID::AssetLogger, assetName), 88);
    EXPECT_EQ(offsetof(QID::AssetLogger, amount), 96);
    EXPECT_EQ(offsetof(QID::AssetLogger, _terminator), 104);
    EXPECT_EQ(offsetof(QID::MessageLogger, from), 8);
    EXPECT_EQ(offsetof(QID::MessageLogger, to), 24);
    EXPECT_EQ(offsetof(QID::MessageLogger, sender), 40);
    EXPECT_EQ(offsetof(QID::MessageLogger, recipient), 72);
    EXPECT_EQ(offsetof(QID::MessageLogger, fee), 104);
    EXPECT_EQ(offsetof(QID::MessageLogger, burned), 112);
    EXPECT_EQ(offsetof(QID::MessageLogger, length), 120);
    EXPECT_EQ(offsetof(QID::MessageLogger, _terminator), 128);
}

TEST(ContractQid, StateSize)
{
    std::cout << "STATE_SIZE QID " << sizeof(QID::StateData) << std::endl;
    EXPECT_LT(sizeof(QID::StateData), 80000000ULL);
}
