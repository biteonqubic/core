using namespace QPI;

// ============================================================================
// QID - QUBIC ID, on-chain names for wallets
//
// Names:
//   3 to 15 characters, only A-Z and 0-9 (upper case, the contract does not
//   accept lower case). A name is a 16 byte key: ASCII characters in order,
//   the rest 0. The first 8 bytes of a name with up to 7 characters are the
//   same number as a Qubic asset name with these characters.
//   A wallet owns a name forever (no rent). Every name gets a permanent id
//   (1, 2, 3, ... in order of registration) that never changes. Inside the
//   contract a name is stored once; all other tables use its id. Every wallet
//   keeps the ids of its names (at most namesPerWallet, never more than
//   QID_NAMES_PER_WALLET), so "names of a wallet" is one read.
//
// Protection (checked on chain when a name is registered):
//   Protected names (QUBIC, QUBICNETWORK, QUBICORG) can never be registered.
//   Contract names (assets with the zero issuer) can never be registered.
//   Contracts cannot own names or make offers (refunds and payments go only to wallets,
//   so they cannot fail and never run another contract's code with QID's execution fees).
//   A name that is an asset name can only be registered by an issuer of that
//   asset (first come).
//
// Price: basePrice * multiplier of the name length (3, 4, 5, 6, 7, 8+).
//   The 6 multipliers are one setting: 3 digits each, 3 characters first
//   (100075050025005001 = 100, 75, 50, 25, 5, 1). A decision changes all of
//   them together and is applied only if a shorter name is never cheaper than
//   a longer one and every multiplier is inside its bounds.
//
// Market: fixed price sale (BuyName) and one offer per name (MakeOffer, the
//   highest one; a higher offer refunds the previous one). An offer runs for the
//   offer duration setting (in epochs), never ending before the offer it
//   replaces, and is refunded when it expires. On every sale the contract keeps
//   the commission and pays the royalty to the creator of the name (set once at
//   registration, at most maxRoyalty). Every change of owner removes the sale
//   price of the name.
//
// Assets bound to a name: the owner gives the management rights of an asset (token or
//   contract share) to QID and binds an amount to one of his names (BindAsset). The
//   shares stay in the owner's wallet. When the name changes owner, the bound shares
//   move with it to the new owner's wallet and stay bound. Only the owner can unbind
//   (UnbindAsset), never while the name is for sale; unbound shares stay managed by QID
//   and can be bound again. Unbinding refunds the current offer of the name and raises the
//   unbindCount of the name; BuyName and MakeOffer carry the unbindCount the caller read and are
//   refused if it changed, so a buyer or bidder never gets less than he saw. Free shares (managed by QID, not bound) leave QID with the
//   common TransferShareManagementRights procedure (to QX or any other contract).
//   At most QID_MAX_ASSETS_PER_NAME assets per name, QID_MAX_BINDINGS in total.
//
// Messages between names (SendMessage): the owner of the sending name pays the price
//   per byte of the receiving name (set by its owner, never below the DAO minimum) times
//   the length of the message. A part is burned, the rest goes to the owner of the
//   receiving name. The text is not stored; it stays in the transaction.
//
// Settings are changed by BITEDAO decisions inside bounds kept here. The bounds
// are changed by QID shareholders with the standard shareholder proposals.
//
// Revenue (registrations and sale commissions; END_EPOCH, QU balance minus offer escrow): 25 percent
// burned, 50 percent QID shareholders, 25 percent BITEDAO. Remainders are burned. Action fees are not
// revenue: they are burned at once.
// ============================================================================

constexpr uint64 QID_ASSET_NAME = 4475217ULL; // "QID", contract shares

// Capacity. Hash maps are kept at most 3/4 full, so lookups stay short.
constexpr uint64 QID_NAME_SLOTS = 262144;
constexpr uint64 QID_MAX_NAMES = 196608;          // name ids are 1 to QID_MAX_NAMES
constexpr uint64 QID_SIDE_SLOTS = 65536;          // sale prices, offers
constexpr uint64 QID_MAX_SIDE_ENTRIES = 49152;
constexpr uint64 QID_NAMES_PER_WALLET = 16;
constexpr uint64 QID_PAGE = 64;

constexpr uint64 QID_MIN_LENGTH = 3;
constexpr uint64 QID_MAX_LENGTH = 15;

// Assets bound to names: one list shared by all names (kept at most 3/4 full)
constexpr uint64 QID_BINDING_SLOTS = 32768;
constexpr uint64 QID_MAX_BINDINGS = 24576;
constexpr uint64 QID_MAX_ASSETS_PER_NAME = 8;

// Messages between names
constexpr uint64 QID_MESSAGE_BYTES = 512;           // space in the input, also the absolute maximum length
constexpr sint64 QID_MAX_MESSAGE_PRICE = 1000000LL; // highest price per byte an owner can set

// Protected names, never registered: QUBIC, QUBICNETWORK, QUBICORG
constexpr uint64 QID_PROTECTED_QUBIC_LO = 288991892817ULL;
constexpr uint64 QID_PROTECTED_QUBICNETWORK_LO = 6072345723477841233ULL;
constexpr uint64 QID_PROTECTED_QUBICNETWORK_HI = 1263685463ULL;
constexpr uint64 QID_PROTECTED_QUBICORG_LO = 5139257275193644369ULL;

// Revenue split in percent (fixed, nobody can change it)
constexpr uint64 QID_BURN_PERCENT = 25;
constexpr uint64 QID_SHAREHOLDER_PERCENT = 50;
constexpr uint64 QID_DAO_PERCENT = 25;
static_assert(QID_BURN_PERCENT + QID_SHAREHOLDER_PERCENT + QID_DAO_PERCENT == 100);

// Settings in BITEDAO (contract index of QID, setting number). Range number = setting number.
constexpr uint16 QID_SETTING_BASE_PRICE = 0;
constexpr uint16 QID_SETTING_MULTIPLIERS = 1;   // 6 multipliers, 3 digits each, 3 characters first
constexpr uint16 QID_SETTING_MAX_ROYALTY = 2;   // permille
constexpr uint16 QID_SETTING_COMMISSION = 3;    // permille
constexpr uint16 QID_SETTING_ACTION_FEE = 4;    // transfer and other owner actions, offer cancel
constexpr uint16 QID_SETTING_NAMES_PER_WALLET = 5;
constexpr uint16 QID_SETTING_OFFER_EPOCHS = 6;  // an offer runs until the end of epoch current + value - 1
constexpr uint16 QID_SETTING_MESSAGE_MIN_PRICE = 7; // QU per byte, the lowest price of a message
constexpr uint16 QID_SETTING_MESSAGE_BURN = 8;      // percent of a message fee that is burned
constexpr uint16 QID_SETTING_MESSAGE_MAX_BYTES = 9; // longest message
constexpr uint16 QID_SETTING_COUNT = 10;
constexpr uint64 QID_MULTIPLIER_COUNT = 6;       // 3, 4, 5, 6, 7 and 8+ characters
constexpr uint64 QID_MULTIPLIER_BASE = 1000;     // 3 digits per multiplier

// Bounds (changed by shareholders), one range per setting. For the multipliers
// the bounds apply to each multiplier.
constexpr uint64 QID_RANGE_COUNT = 10;
constexpr uint64 QID_SH_VAR_COUNT = 20;           // variable v: range v >> 1, lower bound if v is even, upper bound if odd
constexpr sint64 QID_SHAREHOLDER_PROPOSAL_FEE = 100LL;

// Name status (GetName)
constexpr uint64 QID_STATUS_FREE = 0;
constexpr uint64 QID_STATUS_OWNED = 1;
constexpr uint64 QID_STATUS_PROTECTED = 2;
constexpr uint64 QID_STATUS_CONTRACT_NAME = 3;
constexpr uint64 QID_STATUS_ASSET_NAME = 4;
constexpr uint64 QID_STATUS_INVALID = 5;

// Reasons of an owner change and of an ended offer
constexpr uint64 QID_REASON_TRANSFER = 0;
constexpr uint64 QID_REASON_SALE = 1;
constexpr uint64 QID_REASON_OFFER = 2;
constexpr uint64 QID_OFFER_CANCELLED = 0;
constexpr uint64 QID_OFFER_OUTBID = 1;
constexpr uint64 QID_OFFER_EXPIRED = 2;
constexpr uint64 QID_OFFER_ACCEPTED = 3;
constexpr uint64 QID_OFFER_BIDDER_OWNS = 4;
constexpr uint64 QID_OFFER_ASSETS_REDUCED = 5;

// Return codes
constexpr uint8 QID_OK = 0;
constexpr uint8 QID_ERROR_INVALID_NAME = 1;
constexpr uint8 QID_ERROR_NAME_TAKEN = 2;
constexpr uint8 QID_ERROR_PROTECTED = 3;
constexpr uint8 QID_ERROR_CONTRACT_NAME = 4;
constexpr uint8 QID_ERROR_ASSET_NAME = 5;
constexpr uint8 QID_ERROR_INSUFFICIENT_FUNDS = 6;
constexpr uint8 QID_ERROR_WALLET_FULL = 7;
constexpr uint8 QID_ERROR_CAPACITY_FULL = 8;
constexpr uint8 QID_ERROR_NOT_OWNER = 9;
constexpr uint8 QID_ERROR_INVALID_INPUT = 10;
constexpr uint8 QID_ERROR_NOT_FOR_SALE = 11;
constexpr uint8 QID_ERROR_PRICE_CHANGED = 12;
constexpr uint8 QID_ERROR_OFFER_TOO_LOW = 13;
constexpr uint8 QID_ERROR_NO_OFFER = 14;
constexpr uint8 QID_ERROR_NOT_BIDDER = 15;
constexpr uint8 QID_ERROR_ROYALTY_TOO_HIGH = 16;
constexpr uint8 QID_ERROR_NOT_REGISTERED = 17;
constexpr uint8 QID_ERROR_NO_CHANGE = 18;        // the action would change nothing (refunded, no fee)
constexpr uint8 QID_ERROR_TOO_MANY_ASSETS = 19;  // the name has QID_MAX_ASSETS_PER_NAME assets
constexpr uint8 QID_ERROR_NOT_ENOUGH_FREE_ASSETS = 20; // not enough shares managed by QID and not bound
constexpr uint8 QID_ERROR_FOR_SALE = 21;         // assets cannot be unbound while the name is for sale
constexpr uint8 QID_ERROR_NOT_BOUND = 22;        // the name has fewer shares of this asset
constexpr uint8 QID_ERROR_ASSET_TRANSFER_FAILED = 23; // bound assets could not move with the name (nothing changed)
constexpr uint8 QID_ERROR_MESSAGE_LENGTH = 24;   // empty, too long, or bytes after the end of the text
constexpr uint8 QID_ERROR_MESSAGE_PRICE = 25;    // below the DAO minimum or above QID_MAX_MESSAGE_PRICE
constexpr uint8 QID_ERROR_ASSETS_CHANGED = 26;   // assets were unbound since the caller read the name (unbindCount)

// Log message types
constexpr uint32 QID_LOG_REGISTERED = 1;
constexpr uint32 QID_LOG_OWNER_CHANGED = 2;
constexpr uint32 QID_LOG_SALE_PRICE_SET = 3;
constexpr uint32 QID_LOG_SOLD = 4;
constexpr uint32 QID_LOG_OFFER_MADE = 5;
constexpr uint32 QID_LOG_OFFER_ENDED = 6;
constexpr uint32 QID_LOG_DISTRIBUTION = 7;
constexpr uint32 QID_LOG_ASSET_BOUND = 8;
constexpr uint32 QID_LOG_ASSET_UNBOUND = 9;
constexpr uint32 QID_LOG_ASSET_RELEASED = 10; // free shares left QID (management rights to another contract)
constexpr uint32 QID_LOG_MESSAGE_PRICE_SET = 11;
constexpr uint32 QID_LOG_MESSAGE = 12;

struct QID2
{
};

struct QID : public ContractBase
{
public:
    DEFINE_SHAREHOLDER_PROPOSAL_TYPES(8, QID_ASSET_NAME);

    // 16 bytes, no padding (hashed with K12 as hash map key)
    struct NameKey
    {
        uint64 lo; // characters 1 to 8
        uint64 hi; // characters 9 to 15, last byte always 0
        bool operator==(const NameKey& o) const { return lo == o.lo && hi == o.hi; }
        bool operator!=(const NameKey& o) const { return lo != o.lo || hi != o.hi; }
    };

    struct NameRecord
    {
        id owner;
        id creator;
        uint32 royaltyPermille; // fixed at registration
        uint32 nameId;          // permanent id, 1 for the first registered name
        uint64 unbindCount;     // grows with every UnbindAsset; BuyName and MakeOffer check it
    };

    struct WalletNames
    {
        Array<uint32, QID_NAMES_PER_WALLET> nameIds; // first count entries are used
        uint64 count;
    };

    struct Offer
    {
        id bidder;
        sint64 amount;
        uint64 lastEpoch; // valid until the end of this epoch
    };

    struct AssetBinding
    {
        Asset asset;
        sint64 amount;
    };

    struct NameView
    {
        NameKey name;
        NameRecord record;
    };

    struct ListingView
    {
        NameKey name;
        id owner;
        sint64 price;
        uint64 nameId;
    };

    struct OfferView
    {
        NameKey name;
        Offer offer;
        uint64 nameId;
    };

    struct NameLogger
    {
        uint32 contractIndex;
        uint32 type;
        NameKey name;
        id who;
        id other;
        sint64 amount;
        uint64 extra;
        sint8 _terminator;
    };

    struct SaleLogger
    {
        uint32 contractIndex;
        uint32 type;
        NameKey name;
        id seller;
        id buyer;
        sint64 price;
        sint64 commission;
        sint64 royalty;
        sint8 _terminator;
    };

    struct AssetLogger
    {
        uint32 contractIndex;
        uint32 type;
        NameKey name; // zero for ASSET_RELEASED
        id owner;
        id issuer;
        uint64 assetName;
        sint64 amount;
        sint8 _terminator;
    };

    struct MessageLogger
    {
        uint32 contractIndex;
        uint32 type;
        NameKey from;
        NameKey to;
        id sender;
        id recipient;
        sint64 fee;
        sint64 burned;
        uint64 length;
        sint8 _terminator;
    };

    struct DistributionLogger
    {
        uint32 contractIndex;
        uint32 type;
        uint64 revenue;        // QU balance minus escrow
        uint64 toShareholders;
        uint64 toDao;
        uint64 burned;
        sint8 _terminator;
    };

    struct StateData
    {
        HashMap<NameKey, NameRecord, QID_NAME_SLOTS> names;
        Array<NameKey, QID_NAME_SLOTS> nameById;           // index = name id (0 unused)
        HashMap<id, WalletNames, QID_NAME_SLOTS> wallets;
        HashMap<uint64, sint64, QID_SIDE_SLOTS> listings;  // name id -> sale price
        HashMap<uint64, Offer, QID_SIDE_SLOTS> offers;     // name id -> offer
        uint64 offerEscrow;   // QU of open offers
        Collection<AssetBinding, QID_BINDING_SLOTS> bindings; // point of view = id(name id, 0, 0, 0)
        HashMap<uint64, sint64, QID_SIDE_SLOTS> messagePrices; // name id -> price per byte set by the owner

        // settings (index = setting number), changed by BITEDAO decisions
        Array<sint64, 16> settings;
        Array<sint64, 8> multipliers; // the multiplier setting split up: index 0 = 3 characters ... 5 = 8+
        // bounds (index = range = setting number), changed by shareholder proposals
        Array<sint64, 16> lowerBounds;
        Array<sint64, 16> upperBounds;

        // statistics
        uint64 totalRegistered; // also the id of the last registered name
        uint64 totalIncome;     // registrations and commissions (action fees are burned)
        uint64 totalRoyalties;
        uint64 totalDistributedToShareholders;
        uint64 totalSentToDao;
        uint64 totalBurned;
        uint64 totalMessages;
        uint64 totalMessageFees;
        uint64 totalMessageBurned;

        // shareholder proposal storage (name required by the QPI macros)
        ProposalVotingT proposals;
    };

    // ======================== INPUT / OUTPUT ========================

    struct GetInfo_input
    {
    };
    struct GetInfo_output
    {
        Array<sint64, 16> settings;    // index = setting number (0..9)
        Array<sint64, 8> multipliers;  // index 0 = 3 characters ... 5 = 8+
        Array<sint64, 16> lowerBounds; // index = range (0..9)
        Array<sint64, 16> upperBounds;
        uint64 nameCount;
        uint64 walletCount;
        uint64 listingCount;
        uint64 offerCount;
        uint64 offerEscrow;
        uint64 totalRegistered;
        uint64 totalIncome;
        uint64 totalRoyalties;
        uint64 totalDistributedToShareholders;
        uint64 totalSentToDao;
        uint64 totalBurned;
        uint64 bindingCount;
        uint64 messagePriceCount;
        uint64 totalMessages;
        uint64 totalMessageFees;
        uint64 totalMessageBurned;
        uint64 maxNames;
    };

    struct GetName_input
    {
        NameKey name;
        id wallet; // for registerCode, may be NULL_ID
    };
    struct GetName_output
    {
        NameRecord record;   // if owned
        Offer offer;         // amount 0 = no offer
        sint64 salePrice;    // 0 = not for sale
        sint64 price;        // registration price of a name of this length (also the minimum offer)
        sint64 messagePrice; // price per byte of a message to this name (owned names)
        uint64 assetCount;   // assets bound to the name
        uint64 status;       // QID_STATUS_*
        uint64 length;
        uint8 registerCode;  // what RegisterName would return for wallet (except payment and capacity checks)
    };

    struct GetNameById_input
    {
        uint64 nameId;
    };
    struct GetNameById_output
    {
        NameKey name;
        NameRecord record;
        bit exists;
    };

    struct GetNamesOf_input
    {
        id wallet;
    };
    struct GetNamesOf_output
    {
        Array<NameKey, QID_NAMES_PER_WALLET> names;
        Array<uint32, QID_NAMES_PER_WALLET> nameIds;
        uint64 count;
    };
    struct GetNamesOf_locals
    {
        WalletNames walletNames;
        uint64 i;
    };

    struct GetNames_input
    {
        sint64 afterIndex; // NULL_INDEX for the first page, else nextIndex of the previous page
    };
    struct GetNames_output
    {
        Array<NameView, QID_PAGE> entries;
        uint64 count;
        sint64 nextIndex; // NULL_INDEX if this is the last page
    };
    struct GetNames_locals
    {
        sint64 idx;
        NameView view;
    };

    struct GetListings_input
    {
        sint64 afterIndex;
    };
    struct GetListings_output
    {
        Array<ListingView, QID_PAGE> entries;
        uint64 count;
        sint64 nextIndex;
    };
    struct GetListings_locals
    {
        sint64 idx;
        ListingView view;
        NameRecord record;
    };

    struct GetOffers_input
    {
        sint64 afterIndex;
    };
    struct GetOffers_output
    {
        Array<OfferView, QID_PAGE> entries;
        uint64 count;
        sint64 nextIndex;
    };
    struct GetOffers_locals
    {
        sint64 idx;
        OfferView view;
    };

    struct RegisterName_input
    {
        NameKey name;
        uint64 royaltyPermille;
    };
    struct RegisterName_output
    {
        sint64 price;
        uint64 nameId;
        uint8 returnCode;
    };

    struct TransferName_input
    {
        NameKey name;
        id newOwner;
    };
    struct TransferName_output
    {
        uint8 returnCode;
    };

    struct SetSalePrice_input
    {
        NameKey name;
        sint64 price; // 0 removes the name from sale
    };
    struct SetSalePrice_output
    {
        uint8 returnCode;
    };

    struct BuyName_input
    {
        NameKey name;
        sint64 maxPrice;    // protects the buyer if the seller raises the price
        uint64 unbindCount; // as read with GetNameAssets, with the asset list shown to the caller: protects the buyer if assets are unbound before the purchase
    };
    struct BuyName_output
    {
        uint8 returnCode;
    };

    struct MakeOffer_input
    {
        NameKey name;
        uint64 unbindCount; // as read with GetNameAssets, with the asset list shown to the caller: protects the bidder if assets are unbound before the offer
    };
    struct MakeOffer_output
    {
        uint8 returnCode;
    };

    struct CancelOffer_input
    {
        NameKey name;
    };
    struct CancelOffer_output
    {
        uint8 returnCode;
    };

    struct AcceptOffer_input
    {
        NameKey name;
    };
    struct AcceptOffer_output
    {
        uint8 returnCode;
    };

    struct GetNameAssets_input
    {
        NameKey name;
    };
    struct GetNameAssets_output
    {
        Array<AssetBinding, QID_MAX_ASSETS_PER_NAME> assets;
        uint64 count;
        uint64 unbindCount; // read together with the assets: the value to put in BuyName and MakeOffer
    };
    struct GetNameAssets_locals
    {
        NameRecord record;
        sint64 idx;
    };

    struct GetFreeAssets_input
    {
        id wallet;
        Asset asset;
    };
    struct GetFreeAssets_output
    {
        sint64 managed; // shares of wallet managed by QID
        sint64 bound;   // part of managed bound to names of wallet
        sint64 free;    // can be bound or released
    };

    struct BindAsset_input
    {
        NameKey name;
        Asset asset;
        sint64 amount; // shares to add to the name
    };
    struct BindAsset_output
    {
        uint8 returnCode;
    };

    struct UnbindAsset_input
    {
        NameKey name;
        Asset asset;
        sint64 amount; // shares to take from the name; they stay managed by QID, free
    };
    struct UnbindAsset_output
    {
        uint8 returnCode;
    };

    // Common procedure of Qubic contracts (same name and layout as in QX): moves the management rights
    // of free shares of the caller to another contract. The caller pays the fee of that contract.
    struct TransferShareManagementRights_input
    {
        Asset asset;
        sint64 numberOfShares;
        uint32 newManagingContractIndex;
    };
    struct TransferShareManagementRights_output
    {
        sint64 transferredNumberOfShares;
    };

    struct SetMessagePrice_input
    {
        NameKey name;
        sint64 price; // per byte; 0 removes it (the DAO minimum applies)
    };
    struct SetMessagePrice_output
    {
        uint8 returnCode;
    };

    struct SendMessage_input
    {
        NameKey from; // owned by the sender
        NameKey to;
        Array<uint8, QID_MESSAGE_BYTES> text; // UTF-8 bytes, then only zero bytes
    };
    struct SendMessage_output
    {
        uint8 returnCode;
    };

    // ---- private helpers ----

    struct FindBinding_input
    {
        uint64 nameId;
        Asset asset;
    };
    struct FindBinding_output
    {
        sint64 index; // NULL_INDEX if the name has no shares of the asset
        sint64 amount;
        uint64 count; // assets bound to the name
    };
    struct FindBinding_locals
    {
        sint64 idx;
        AssetBinding binding;
    };

    struct BoundAmount_input
    {
        id wallet;
        Asset asset;
    };
    struct BoundAmount_output
    {
        sint64 amount; // shares of the asset bound to all names of wallet
    };
    struct BoundAmount_locals
    {
        WalletNames walletNames;
        uint64 i;
        sint64 idx;
        AssetBinding binding;
    };

    struct MoveAssets_input
    {
        uint64 nameId;
        id from;
        id to;
    };
    struct MoveAssets_output
    {
        bit ok; // false: nothing moved
    };
    struct MoveAssets_locals
    {
        sint64 idx;
        AssetBinding binding;
        uint64 moved;
        uint64 k;
    };

    struct MessagePrice_input
    {
        uint64 nameId;
    };
    struct MessagePrice_output
    {
        sint64 price;
    };
    struct MessagePrice_locals
    {
        sint64 custom;
    };

    struct NamePrice_input
    {
        NameKey name;
    };
    struct NamePrice_output
    {
        sint64 price;  // 0 if the name is not valid
        uint64 length; // 0 if the name is not valid
    };
    struct NamePrice_locals
    {
        uint64 i;
        uint64 c;
        bit ended;
        uint64 multiplierIndex;
    };

    struct Inspect_input
    {
        NameKey name;
        id wallet;
        bit checkAssets; // false: stop before the asset checks (status FREE if nothing else applies)
    };
    struct Inspect_output
    {
        sint64 price;
        uint64 status;
        uint64 length;
        uint8 registerCode;
    };
    struct Inspect_locals
    {
        NamePrice_input priceInput;
        NamePrice_output priceOutput;
        AssetIssuanceIterator iter;
    };

    struct WalletRoom_input
    {
        id wallet;
    };
    struct WalletRoom_output
    {
        bit room;
    };
    struct WalletRoom_locals
    {
        WalletNames walletNames;
    };

    struct AddName_input
    {
        id wallet;
        uint64 nameId;
    };
    typedef NoData AddName_output;
    struct AddName_locals
    {
        WalletNames walletNames;
    };

    struct RemoveName_input
    {
        id wallet;
        uint64 nameId;
    };
    typedef NoData RemoveName_output;
    struct RemoveName_locals
    {
        WalletNames walletNames;
        uint64 i;
    };

    struct ChangeOwner_input
    {
        NameKey name;
        id newOwner;
        sint64 price;
        uint64 reason;
    };
    typedef NoData ChangeOwner_output;
    struct ChangeOwner_locals
    {
        NameRecord record;
        id previousOwner;
        Offer offer;
        AddName_input addInput;
        AddName_output addOutput;
        RemoveName_input removeInput;
        RemoveName_output removeOutput;
        NameLogger logger;
    };

    struct PaySale_input
    {
        NameKey name;
        NameRecord record; // seller is record.owner
        id buyer;
        sint64 price;
    };
    typedef NoData PaySale_output;
    struct PaySale_locals
    {
        sint64 commission;
        sint64 royalty;
        SaleLogger logger;
    };

    typedef NoData ClampSettings_input;
    typedef NoData ClampSettings_output;
    struct ClampSettings_locals
    {
        uint64 s;
        sint64 value;
        sint64 packed;
        bit changed;
    };

    struct SyncDaoSetting_input
    {
        uint16 settingNumber;
    };
    typedef NoData SyncDaoSetting_output;
    struct SyncDaoSetting_locals
    {
        uint64 k;
        uint64 rest;
        sint64 lower;
        sint64 upper;
        Array<sint64, 8> candidate;
        bit valid;
        bit changed;
        BITEDAO::RegisterSetting_input registerInput;
        BITEDAO::RegisterSetting_output registerOutput;
        BITEDAO::GetSetting_input getInput;
        BITEDAO::GetSetting_output getOutput;
    };

    struct RegisterName_locals
    {
        Inspect_input inspectInput;
        Inspect_output inspectOutput;
        WalletRoom_input roomInput;
        WalletRoom_output roomOutput;
        AddName_input addInput;
        AddName_output addOutput;
        NameRecord record;
        NameLogger logger;
    };

    struct TransferName_locals
    {
        NameRecord record;
        WalletRoom_input roomInput;
        WalletRoom_output roomOutput;
        MoveAssets_input moveInput;
        MoveAssets_output moveOutput;
        ChangeOwner_input changeInput;
        ChangeOwner_output changeOutput;
        sint64 fee;
    };

    struct SetSalePrice_locals
    {
        NameRecord record;
        sint64 current;
        sint64 fee;
        NameLogger logger;
    };

    struct BuyName_locals
    {
        NameRecord record;
        sint64 price;
        WalletRoom_input roomInput;
        WalletRoom_output roomOutput;
        MoveAssets_input moveInput;
        MoveAssets_output moveOutput;
        PaySale_input payInput;
        PaySale_output payOutput;
        ChangeOwner_input changeInput;
        ChangeOwner_output changeOutput;
    };

    struct MakeOffer_locals
    {
        sint64 fee;
        sint64 amount;
        NamePrice_input priceInput;
        NamePrice_output priceOutput;
        NameRecord record;
        Offer previous;
        Offer offer;
        bit hasPrevious;
        NameLogger logger;
    };

    struct CancelOffer_locals
    {
        NameRecord record;
        Offer offer;
        sint64 fee;
        NameLogger logger;
    };

    struct AcceptOffer_locals
    {
        NameRecord record;
        Offer offer;
        sint64 fee;
        WalletRoom_input roomInput;
        WalletRoom_output roomOutput;
        MoveAssets_input moveInput;
        MoveAssets_output moveOutput;
        PaySale_input payInput;
        PaySale_output payOutput;
        ChangeOwner_input changeInput;
        ChangeOwner_output changeOutput;
        NameLogger logger;
    };

    struct GetName_locals
    {
        Inspect_input inspectInput;
        Inspect_output inspectOutput;
        WalletRoom_input roomInput;
        WalletRoom_output roomOutput;
        MessagePrice_input messageInput;
        MessagePrice_output messageOutput;
    };

    struct GetFreeAssets_locals
    {
        BoundAmount_input boundInput;
        BoundAmount_output boundOutput;
    };

    struct BindAsset_locals
    {
        NameRecord record;
        sint64 fee;
        sint64 managed;
        BoundAmount_input boundInput;
        BoundAmount_output boundOutput;
        FindBinding_input findInput;
        FindBinding_output findOutput;
        AssetBinding binding;
        AssetLogger logger;
    };

    struct UnbindAsset_locals
    {
        sint64 fee;
        NameRecord record;
        FindBinding_input findInput;
        FindBinding_output findOutput;
        AssetBinding binding;
        Offer offer;
        AssetLogger logger;
        NameLogger offerLogger;
    };

    struct TransferShareManagementRights_locals
    {
        sint64 managed;
        BoundAmount_input boundInput;
        BoundAmount_output boundOutput;
        sint64 result;
        AssetLogger logger;
    };

    struct SetMessagePrice_locals
    {
        NameRecord record;
        sint64 current;
        sint64 fee;
        NameLogger logger;
    };

    struct SendMessage_locals
    {
        NameRecord fromRecord;
        NameRecord toRecord;
        uint64 i;
        uint64 length;
        bit ended;
        bit valid;
        MessagePrice_input priceInput;
        MessagePrice_output priceOutput;
        sint64 fee;
        sint64 burned;
        MessageLogger logger;
    };

    // ======================== PRIVATE HELPERS ========================

    // Checks the characters and gives the registration price of the name (0 if it is not a valid name).
    PRIVATE_FUNCTION_WITH_LOCALS(NamePrice)
    {
        output.price = 0;
        output.length = 0;

        // 3 to 15 characters A-Z (65-90) or 0-9 (48-57), then only zero bytes
        locals.ended = false;
        for (locals.i = 0; locals.i < 16; locals.i++)
        {
            if (locals.i < 8)
            {
                locals.c = (input.name.lo >> (locals.i * 8)) & 255ULL;
            }
            else
            {
                locals.c = (input.name.hi >> ((locals.i - 8) * 8)) & 255ULL;
            }
            if (locals.c == 0)
            {
                locals.ended = true;
                continue;
            }
            if (locals.ended || !((locals.c >= 48 && locals.c <= 57) || (locals.c >= 65 && locals.c <= 90)))
            {
                output.length = 0;
                return;
            }
            output.length = output.length + 1;
        }
        if (output.length < QID_MIN_LENGTH || output.length > QID_MAX_LENGTH)
        {
            output.length = 0;
            return;
        }
        locals.multiplierIndex = output.length - QID_MIN_LENGTH;
        if (locals.multiplierIndex >= QID_MULTIPLIER_COUNT)
        {
            locals.multiplierIndex = QID_MULTIPLIER_COUNT - 1;
        }
        output.price = state.get().settings.get(QID_SETTING_BASE_PRICE) * state.get().multipliers.get(locals.multiplierIndex);
    }

    // Checks the name and tells what it is and whether wallet could register it (payment and capacity not checked).
    PRIVATE_FUNCTION_WITH_LOCALS(Inspect)
    {
        output.status = QID_STATUS_INVALID;
        output.registerCode = QID_ERROR_INVALID_NAME;
        locals.priceInput.name = input.name;
        CALL(NamePrice, locals.priceInput, locals.priceOutput);
        output.price = locals.priceOutput.price;
        output.length = locals.priceOutput.length;
        if (output.length == 0)
        {
            return;
        }

        if (state.get().names.contains(input.name))
        {
            output.status = QID_STATUS_OWNED;
            output.registerCode = QID_ERROR_NAME_TAKEN;
            return;
        }
        if ((input.name.hi == 0 && (input.name.lo == QID_PROTECTED_QUBIC_LO || input.name.lo == QID_PROTECTED_QUBICORG_LO))
            || (input.name.lo == QID_PROTECTED_QUBICNETWORK_LO && input.name.hi == QID_PROTECTED_QUBICNETWORK_HI))
        {
            output.status = QID_STATUS_PROTECTED;
            output.registerCode = QID_ERROR_PROTECTED;
            return;
        }

        // Asset names have at most 7 characters and start with a letter.
        output.status = QID_STATUS_FREE;
        output.registerCode = QID_OK;
        if (!input.checkAssets || output.length > 7 || (input.name.lo & 255ULL) < 65)
        {
            return;
        }
        // Contract shares have the zero issuer. Both lookups below are direct (no scan).
        if (qpi.isAssetIssued(NULL_ID, input.name.lo))
        {
            output.status = QID_STATUS_CONTRACT_NAME;
            output.registerCode = QID_ERROR_CONTRACT_NAME;
            return;
        }
        if (input.wallet != NULL_ID && qpi.isAssetIssued(input.wallet, input.name.lo))
        {
            output.status = QID_STATUS_ASSET_NAME;
            return;
        }
        // Is there an asset with this name from any other issuer? This walks the list of all issuances.
        locals.iter.begin(AssetIssuanceSelect::byName(input.name.lo));
        if (!locals.iter.reachedEnd())
        {
            output.status = QID_STATUS_ASSET_NAME;
            output.registerCode = QID_ERROR_ASSET_NAME;
        }
    }

    // Can wallet get one more name?
    PRIVATE_FUNCTION_WITH_LOCALS(WalletRoom)
    {
        output.room = true;
        if (state.get().wallets.get(input.wallet, locals.walletNames))
        {
            if (locals.walletNames.count >= QID_NAMES_PER_WALLET
                || locals.walletNames.count >= (uint64)state.get().settings.get(QID_SETTING_NAMES_PER_WALLET))
            {
                output.room = false;
            }
        }
    }

    // Adds a name id to the list of wallet. WalletRoom must be checked before.
    PRIVATE_PROCEDURE_WITH_LOCALS(AddName)
    {
        if (!state.get().wallets.get(input.wallet, locals.walletNames))
        {
            setMemory(locals.walletNames, 0);
        }
        locals.walletNames.nameIds.set(locals.walletNames.count, (uint32)input.nameId);
        locals.walletNames.count = locals.walletNames.count + 1;
        state.mut().wallets.set(input.wallet, locals.walletNames);
    }

    // Removes a name id from the list of wallet (the last entry takes its place).
    PRIVATE_PROCEDURE_WITH_LOCALS(RemoveName)
    {
        if (!state.get().wallets.get(input.wallet, locals.walletNames))
        {
            return;
        }
        for (locals.i = 0; locals.i < locals.walletNames.count; locals.i++)
        {
            if ((uint64)locals.walletNames.nameIds.get(locals.i) == input.nameId)
            {
                locals.walletNames.count = locals.walletNames.count - 1;
                locals.walletNames.nameIds.set(locals.i, locals.walletNames.nameIds.get(locals.walletNames.count));
                locals.walletNames.nameIds.set(locals.walletNames.count, 0);
                break;
            }
        }
        if (locals.walletNames.count == 0)
        {
            state.mut().wallets.removeByKey(input.wallet);
        }
        else
        {
            state.mut().wallets.replace(input.wallet, locals.walletNames);
        }
    }

    // Moves an owned name to newOwner. WalletRoom(newOwner) must be checked before.
    PRIVATE_PROCEDURE_WITH_LOCALS(ChangeOwner)
    {
        state.get().names.get(input.name, locals.record);
        locals.previousOwner = locals.record.owner;

        locals.removeInput.wallet = locals.previousOwner;
        locals.removeInput.nameId = locals.record.nameId;
        CALL(RemoveName, locals.removeInput, locals.removeOutput);
        locals.addInput.wallet = input.newOwner;
        locals.addInput.nameId = locals.record.nameId;
        CALL(AddName, locals.addInput, locals.addOutput);

        locals.record.owner = input.newOwner;
        state.mut().names.replace(input.name, locals.record);
        state.mut().listings.removeByKey(locals.record.nameId);

        // An offer of the new owner on his own name is refunded.
        if (state.get().offers.get(locals.record.nameId, locals.offer) && locals.offer.bidder == input.newOwner)
        {
            state.mut().offers.removeByKey(locals.record.nameId);
            state.mut().offerEscrow = state.get().offerEscrow - (uint64)locals.offer.amount;
            qpi.transfer(locals.offer.bidder, locals.offer.amount);
            locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_ENDED, input.name, locals.offer.bidder, input.newOwner, locals.offer.amount, QID_OFFER_BIDDER_OWNS, 0 };
            LOG_INFO(locals.logger);
        }

        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OWNER_CHANGED, input.name, locals.previousOwner, input.newOwner, input.price, input.reason, 0 };
        LOG_INFO(locals.logger);
    }

    // Pays a sale: commission stays in QID, royalty to the creator, the rest to the seller (record.owner).
    PRIVATE_PROCEDURE_WITH_LOCALS(PaySale)
    {
        locals.commission = (sint64)div((uint128)(uint64)input.price * (uint128)(uint64)state.get().settings.get(QID_SETTING_COMMISSION), (uint128)1000ULL).low;
        locals.royalty = (sint64)div((uint128)(uint64)input.price * (uint128)input.record.royaltyPermille, (uint128)1000ULL).low;
        if (locals.royalty > 0)
        {
            qpi.transfer(input.record.creator, locals.royalty);
            state.mut().totalRoyalties = state.get().totalRoyalties + (uint64)locals.royalty;
        }
        if (input.price - locals.commission - locals.royalty > 0)
        {
            qpi.transfer(input.record.owner, input.price - locals.commission - locals.royalty);
        }
        state.mut().totalIncome = state.get().totalIncome + (uint64)locals.commission;

        locals.logger = SaleLogger{ CONTRACT_INDEX, QID_LOG_SOLD, input.name, input.record.owner, input.buyer, input.price, locals.commission, locals.royalty, 0 };
        LOG_INFO(locals.logger);
    }

    // Finds the shares of asset bound to a name (at most QID_MAX_ASSETS_PER_NAME entries are checked).
    PRIVATE_FUNCTION_WITH_LOCALS(FindBinding)
    {
        output.index = NULL_INDEX;
        output.amount = 0;
        output.count = 0;
        for (locals.idx = state.get().bindings.headIndex(id(input.nameId, 0, 0, 0));
             locals.idx != NULL_INDEX;
             locals.idx = state.get().bindings.nextElementIndex(locals.idx))
        {
            output.count = output.count + 1;
            locals.binding = state.get().bindings.element(locals.idx);
            if (locals.binding.asset.issuer == input.asset.issuer && locals.binding.asset.assetName == input.asset.assetName)
            {
                output.index = locals.idx;
                output.amount = locals.binding.amount;
            }
        }
    }

    // Shares of asset bound to all names of wallet (at most 16 names with 8 assets each are checked).
    PRIVATE_FUNCTION_WITH_LOCALS(BoundAmount)
    {
        output.amount = 0;
        if (!state.get().wallets.get(input.wallet, locals.walletNames))
        {
            return;
        }
        for (locals.i = 0; locals.i < locals.walletNames.count; locals.i++)
        {
            for (locals.idx = state.get().bindings.headIndex(id((uint64)locals.walletNames.nameIds.get(locals.i), 0, 0, 0));
                 locals.idx != NULL_INDEX;
                 locals.idx = state.get().bindings.nextElementIndex(locals.idx))
            {
                locals.binding = state.get().bindings.element(locals.idx);
                if (locals.binding.asset.issuer == input.asset.issuer && locals.binding.asset.assetName == input.asset.assetName)
                {
                    output.amount = output.amount + locals.binding.amount;
                }
            }
        }
    }

    // Moves the shares bound to a name from one wallet to another; they stay managed by QID and bound.
    // If one move fails (should never happen), the moves already done are undone and nothing changes.
    PRIVATE_PROCEDURE_WITH_LOCALS(MoveAssets)
    {
        output.ok = true;
        locals.moved = 0;
        for (locals.idx = state.get().bindings.headIndex(id(input.nameId, 0, 0, 0));
             locals.idx != NULL_INDEX;
             locals.idx = state.get().bindings.nextElementIndex(locals.idx))
        {
            locals.binding = state.get().bindings.element(locals.idx);
            if (qpi.transferShareOwnershipAndPossession(locals.binding.asset.assetName, locals.binding.asset.issuer,
                    input.from, input.from, locals.binding.amount, input.to) < 0)
            {
                output.ok = false;
                break;
            }
            locals.moved = locals.moved + 1;
        }
        if (output.ok)
        {
            return;
        }
        locals.k = 0;
        for (locals.idx = state.get().bindings.headIndex(id(input.nameId, 0, 0, 0));
             locals.idx != NULL_INDEX && locals.k < locals.moved;
             locals.idx = state.get().bindings.nextElementIndex(locals.idx))
        {
            locals.binding = state.get().bindings.element(locals.idx);
            qpi.transferShareOwnershipAndPossession(locals.binding.asset.assetName, locals.binding.asset.issuer,
                input.to, input.to, locals.binding.amount, input.from);
            locals.k = locals.k + 1;
        }
    }

    // Price per byte of a message to a name: the owner's price, never below the DAO minimum.
    PRIVATE_FUNCTION_WITH_LOCALS(MessagePrice)
    {
        output.price = state.get().settings.get(QID_SETTING_MESSAGE_MIN_PRICE);
        if (state.get().messagePrices.get(input.nameId, locals.custom) && locals.custom > output.price)
        {
            output.price = locals.custom;
        }
    }

    // Moves the current settings into the current bounds. Clamping every multiplier into the
    // same bounds keeps their order. Only changed values are written.
    PRIVATE_PROCEDURE_WITH_LOCALS(ClampSettings)
    {
        for (locals.s = 0; locals.s < QID_SETTING_COUNT; locals.s++)
        {
            if (locals.s == QID_SETTING_MULTIPLIERS)
            {
                continue;
            }
            locals.value = state.get().settings.get(locals.s);
            if (locals.value < state.get().lowerBounds.get(locals.s))
            {
                state.mut().settings.set(locals.s, state.get().lowerBounds.get(locals.s));
            }
            if (locals.value > state.get().upperBounds.get(locals.s))
            {
                state.mut().settings.set(locals.s, state.get().upperBounds.get(locals.s));
            }
        }

        locals.changed = false;
        locals.packed = 0;
        for (locals.s = 0; locals.s < QID_MULTIPLIER_COUNT; locals.s++)
        {
            locals.value = state.get().multipliers.get(locals.s);
            if (locals.value < state.get().lowerBounds.get(QID_SETTING_MULTIPLIERS))
            {
                locals.value = state.get().lowerBounds.get(QID_SETTING_MULTIPLIERS);
                state.mut().multipliers.set(locals.s, locals.value);
                locals.changed = true;
            }
            if (locals.value > state.get().upperBounds.get(QID_SETTING_MULTIPLIERS))
            {
                locals.value = state.get().upperBounds.get(QID_SETTING_MULTIPLIERS);
                state.mut().multipliers.set(locals.s, locals.value);
                locals.changed = true;
            }
            locals.packed = locals.packed * (sint64)QID_MULTIPLIER_BASE + locals.value;
        }
        if (locals.changed)
        {
            state.mut().settings.set(QID_SETTING_MULTIPLIERS, locals.packed);
        }
    }

    // Registers one setting with its bounds in BITEDAO and applies the DAO decision if it is valid.
    // The multiplier setting is registered with the smallest and largest packed value its bounds allow;
    // a decision is applied only as a whole: every multiplier inside the bounds and a shorter name never
    // cheaper than a longer one. If BITEDAO cannot be called, the last valid value stays.
    // Values are written only if they change (every write marks the state for a new digest).
    PRIVATE_PROCEDURE_WITH_LOCALS(SyncDaoSetting)
    {
        locals.lower = state.get().lowerBounds.get(input.settingNumber);
        locals.upper = state.get().upperBounds.get(input.settingNumber);
        locals.registerInput.settingNumber = input.settingNumber;
        if (input.settingNumber == QID_SETTING_MULTIPLIERS)
        {
            locals.registerInput.lower = 0;
            locals.registerInput.upper = 0;
            for (locals.k = 0; locals.k < QID_MULTIPLIER_COUNT; locals.k++)
            {
                locals.registerInput.lower = locals.registerInput.lower * (sint64)QID_MULTIPLIER_BASE + locals.lower;
                locals.registerInput.upper = locals.registerInput.upper * (sint64)QID_MULTIPLIER_BASE + locals.upper;
            }
        }
        else
        {
            locals.registerInput.lower = locals.lower;
            locals.registerInput.upper = locals.upper;
        }
        INVOKE_OTHER_CONTRACT_PROCEDURE_E(BITEDAO, RegisterSetting, locals.registerInput, locals.registerOutput, 0, registerError);

        locals.getInput.contractIndex = SELF_INDEX;
        locals.getInput.settingNumber = input.settingNumber;
        CALL_OTHER_CONTRACT_FUNCTION_E(BITEDAO, GetSetting, locals.getInput, locals.getOutput, getSettingError);
        if (getSettingError != NoCallError || !locals.getOutput.exists
            || locals.getOutput.value < locals.registerInput.lower || locals.getOutput.value > locals.registerInput.upper
            || locals.getOutput.value == state.get().settings.get(input.settingNumber))
        {
            return;
        }
        if (input.settingNumber != QID_SETTING_MULTIPLIERS)
        {
            state.mut().settings.set(input.settingNumber, locals.getOutput.value);
            return;
        }

        // The DAO decision is applied when it is valid. One that is not valid waits and is applied
        // when the bounds allow it, unless the DAO decides a new value.
        // Split the packed value: the last 3 digits are the 8+ multiplier.
        locals.rest = (uint64)locals.getOutput.value;
        for (locals.k = QID_MULTIPLIER_COUNT; locals.k > 0; locals.k--)
        {
            locals.candidate.set(locals.k - 1, (sint64)mod(locals.rest, QID_MULTIPLIER_BASE));
            locals.rest = div(locals.rest, QID_MULTIPLIER_BASE);
        }
        locals.valid = (locals.rest == 0);
        for (locals.k = 0; locals.k < QID_MULTIPLIER_COUNT; locals.k++)
        {
            if (locals.candidate.get(locals.k) < locals.lower || locals.candidate.get(locals.k) > locals.upper
                || (locals.k > 0 && locals.candidate.get(locals.k) > locals.candidate.get(locals.k - 1)))
            {
                locals.valid = false;
            }
        }
        if (!locals.valid)
        {
            return;
        }
        for (locals.k = 0; locals.k < QID_MULTIPLIER_COUNT; locals.k++)
        {
            state.mut().multipliers.set(locals.k, locals.candidate.get(locals.k));
        }
        state.mut().settings.set(QID_SETTING_MULTIPLIERS, locals.getOutput.value);
    }

    // ======================== FUNCTIONS ========================

    PUBLIC_FUNCTION(GetInfo)
    {
        output.settings = state.get().settings;
        output.multipliers = state.get().multipliers;
        output.lowerBounds = state.get().lowerBounds;
        output.upperBounds = state.get().upperBounds;
        output.nameCount = state.get().names.population();
        output.walletCount = state.get().wallets.population();
        output.listingCount = state.get().listings.population();
        output.offerCount = state.get().offers.population();
        output.offerEscrow = state.get().offerEscrow;
        output.totalRegistered = state.get().totalRegistered;
        output.totalIncome = state.get().totalIncome;
        output.totalRoyalties = state.get().totalRoyalties;
        output.totalDistributedToShareholders = state.get().totalDistributedToShareholders;
        output.totalSentToDao = state.get().totalSentToDao;
        output.totalBurned = state.get().totalBurned;
        output.bindingCount = state.get().bindings.population();
        output.messagePriceCount = state.get().messagePrices.population();
        output.totalMessages = state.get().totalMessages;
        output.totalMessageFees = state.get().totalMessageFees;
        output.totalMessageBurned = state.get().totalMessageBurned;
        output.maxNames = QID_MAX_NAMES;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetName)
    {
        locals.inspectInput.name = input.name;
        locals.inspectInput.wallet = input.wallet;
        locals.inspectInput.checkAssets = true;
        CALL(Inspect, locals.inspectInput, locals.inspectOutput);
        output.status = locals.inspectOutput.status;
        output.length = locals.inspectOutput.length;
        output.price = locals.inspectOutput.price;
        output.registerCode = locals.inspectOutput.registerCode;
        if (input.wallet != NULL_ID && qpi.isContractId(input.wallet))
        {
            output.registerCode = QID_ERROR_INVALID_INPUT; // same as RegisterName: contracts cannot own names
        }
        if (output.registerCode == QID_OK && input.wallet != NULL_ID)
        {
            locals.roomInput.wallet = input.wallet;
            CALL(WalletRoom, locals.roomInput, locals.roomOutput);
            if (!locals.roomOutput.room)
            {
                output.registerCode = QID_ERROR_WALLET_FULL;
            }
        }
        if (output.status != QID_STATUS_OWNED)
        {
            return;
        }
        state.get().names.get(input.name, output.record);
        state.get().listings.get(output.record.nameId, output.salePrice);
        state.get().offers.get(output.record.nameId, output.offer);
        locals.messageInput.nameId = output.record.nameId;
        CALL(MessagePrice, locals.messageInput, locals.messageOutput);
        output.messagePrice = locals.messageOutput.price;
        output.assetCount = state.get().bindings.population(id(output.record.nameId, 0, 0, 0));
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetNameAssets)
    {
        output.count = 0;
        output.unbindCount = 0;
        if (!state.get().names.get(input.name, locals.record))
        {
            return;
        }
        output.unbindCount = locals.record.unbindCount;
        for (locals.idx = state.get().bindings.headIndex(id(locals.record.nameId, 0, 0, 0));
             locals.idx != NULL_INDEX && output.count < QID_MAX_ASSETS_PER_NAME;
             locals.idx = state.get().bindings.nextElementIndex(locals.idx))
        {
            output.assets.set(output.count, state.get().bindings.element(locals.idx));
            output.count = output.count + 1;
        }
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetFreeAssets)
    {
        output.managed = qpi.numberOfShares(input.asset, { input.wallet, SELF_INDEX }, { input.wallet, SELF_INDEX });
        locals.boundInput.wallet = input.wallet;
        locals.boundInput.asset = input.asset;
        CALL(BoundAmount, locals.boundInput, locals.boundOutput);
        output.bound = locals.boundOutput.amount;
        output.free = output.managed - output.bound;
        if (output.free < 0)
        {
            output.free = 0;
        }
    }

    PUBLIC_FUNCTION(GetNameById)
    {
        output.exists = false;
        if (input.nameId == 0 || input.nameId > state.get().totalRegistered)
        {
            return;
        }
        output.name = state.get().nameById.get(input.nameId);
        output.exists = state.get().names.get(output.name, output.record);
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetNamesOf)
    {
        if (!state.get().wallets.get(input.wallet, locals.walletNames))
        {
            return;
        }
        output.nameIds = locals.walletNames.nameIds;
        output.count = locals.walletNames.count;
        for (locals.i = 0; locals.i < locals.walletNames.count; locals.i++)
        {
            output.names.set(locals.i, state.get().nameById.get(locals.walletNames.nameIds.get(locals.i)));
        }
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetNames)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)QID_NAME_SLOTS)
        {
            return;
        }
        for (locals.idx = state.get().names.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().names.nextElementIndex(locals.idx))
        {
            if (output.count >= QID_PAGE)
            {
                return;
            }
            locals.view.name = state.get().names.key(locals.idx);
            locals.view.record = state.get().names.value(locals.idx);
            output.entries.set(output.count, locals.view);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetListings)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)QID_SIDE_SLOTS)
        {
            return;
        }
        for (locals.idx = state.get().listings.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().listings.nextElementIndex(locals.idx))
        {
            if (output.count >= QID_PAGE)
            {
                return;
            }
            locals.view.nameId = state.get().listings.key(locals.idx);
            locals.view.price = state.get().listings.value(locals.idx);
            locals.view.name = state.get().nameById.get(locals.view.nameId);
            state.get().names.get(locals.view.name, locals.record);
            locals.view.owner = locals.record.owner;
            output.entries.set(output.count, locals.view);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    PUBLIC_FUNCTION_WITH_LOCALS(GetOffers)
    {
        output.count = 0;
        output.nextIndex = NULL_INDEX;
        if (input.afterIndex < NULL_INDEX || input.afterIndex >= (sint64)QID_SIDE_SLOTS)
        {
            return;
        }
        for (locals.idx = state.get().offers.nextElementIndex(input.afterIndex);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().offers.nextElementIndex(locals.idx))
        {
            if (output.count >= QID_PAGE)
            {
                return;
            }
            locals.view.nameId = state.get().offers.key(locals.idx);
            locals.view.offer = state.get().offers.value(locals.idx);
            locals.view.name = state.get().nameById.get(locals.view.nameId);
            output.entries.set(output.count, locals.view);
            output.count = output.count + 1;
            output.nextIndex = locals.idx;
        }
        output.nextIndex = NULL_INDEX;
    }

    // ======================== PROCEDURES ========================
    // On any error everything sent is refunded and the state is not changed. Overpayment is refunded.

    PUBLIC_PROCEDURE_WITH_LOCALS(RegisterName)
    {
        // Cheap checks and the payment first; the asset checks (which may walk all issuances) run last.
        locals.inspectInput.name = input.name;
        locals.inspectInput.wallet = qpi.invocator();
        locals.inspectInput.checkAssets = false;
        CALL(Inspect, locals.inspectInput, locals.inspectOutput);
        output.price = locals.inspectOutput.price;
        output.nameId = 0;
        output.returnCode = locals.inspectOutput.registerCode;
        if (qpi.isContractId(qpi.invocator()))
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        if (output.returnCode == QID_OK)
        {
            locals.roomInput.wallet = qpi.invocator();
            CALL(WalletRoom, locals.roomInput, locals.roomOutput);
            if (input.royaltyPermille > (uint64)state.get().settings.get(QID_SETTING_MAX_ROYALTY))
            {
                output.returnCode = QID_ERROR_ROYALTY_TOO_HIGH;
            }
            else if (!locals.roomOutput.room)
            {
                output.returnCode = QID_ERROR_WALLET_FULL;
            }
            else if (state.get().names.population() >= QID_MAX_NAMES)
            {
                output.returnCode = QID_ERROR_CAPACITY_FULL;
            }
            else if (qpi.invocationReward() < output.price)
            {
                output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
            }
            else
            {
                locals.inspectInput.checkAssets = true;
                CALL(Inspect, locals.inspectInput, locals.inspectOutput);
                output.returnCode = locals.inspectOutput.registerCode;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        output.nameId = state.get().totalRegistered + 1;
        locals.record.owner = qpi.invocator();
        locals.record.creator = qpi.invocator();
        locals.record.royaltyPermille = (uint32)input.royaltyPermille;
        locals.record.nameId = (uint32)output.nameId;
        locals.record.unbindCount = 0;
        state.mut().names.set(input.name, locals.record);
        state.mut().nameById.set(output.nameId, input.name);
        locals.addInput.wallet = qpi.invocator();
        locals.addInput.nameId = output.nameId;
        CALL(AddName, locals.addInput, locals.addOutput);
        state.mut().totalRegistered = output.nameId;
        state.mut().totalIncome = state.get().totalIncome + (uint64)output.price;
        if (qpi.invocationReward() > output.price)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - output.price);
        }

        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_REGISTERED, input.name, qpi.invocator(), qpi.invocator(), output.price, input.royaltyPermille, 0 };
        LOG_INFO(locals.logger);
    }

    PUBLIC_PROCEDURE_WITH_LOCALS(TransferName)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (input.newOwner == NULL_ID || input.newOwner == qpi.invocator() || qpi.isContractId(input.newOwner))
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else if (qpi.invocationReward() < locals.fee)
        {
            output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
        }
        else
        {
            locals.roomInput.wallet = input.newOwner;
            CALL(WalletRoom, locals.roomInput, locals.roomOutput);
            if (!locals.roomOutput.room)
            {
                output.returnCode = QID_ERROR_WALLET_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        // Bound assets move with the name; if they cannot, nothing changes.
        locals.moveInput.nameId = locals.record.nameId;
        locals.moveInput.from = locals.record.owner;
        locals.moveInput.to = input.newOwner;
        CALL(MoveAssets, locals.moveInput, locals.moveOutput);
        if (!locals.moveOutput.ok)
        {
            output.returnCode = QID_ERROR_ASSET_TRANSFER_FAILED;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        locals.changeInput.name = input.name;
        locals.changeInput.newOwner = input.newOwner;
        locals.changeInput.price = 0;
        locals.changeInput.reason = QID_REASON_TRANSFER;
        CALL(ChangeOwner, locals.changeInput, locals.changeOutput);
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
    }

    PUBLIC_PROCEDURE_WITH_LOCALS(SetSalePrice)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (input.price < 0 || input.price > MAX_AMOUNT)
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else
        {
            if (!state.get().listings.get(locals.record.nameId, locals.current))
            {
                locals.current = 0;
            }
            if (input.price == locals.current)
            {
                output.returnCode = QID_ERROR_NO_CHANGE;
            }
            else if (qpi.invocationReward() < locals.fee)
            {
                output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
            }
            else if (input.price > 0 && locals.current == 0 && state.get().listings.population() >= QID_MAX_SIDE_ENTRIES)
            {
                output.returnCode = QID_ERROR_CAPACITY_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        if (input.price == 0)
        {
            state.mut().listings.removeByKey(locals.record.nameId);
        }
        else
        {
            state.mut().listings.set(locals.record.nameId, input.price);
        }
        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_SALE_PRICE_SET, input.name, qpi.invocator(), NULL_ID, input.price, 0, 0 };
        LOG_INFO(locals.logger);
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
    }

    PUBLIC_PROCEDURE_WITH_LOCALS(BuyName)
    {
        output.returnCode = QID_OK;
        if (!state.get().names.get(input.name, locals.record) || !state.get().listings.get(locals.record.nameId, locals.price))
        {
            output.returnCode = QID_ERROR_NOT_FOR_SALE;
        }
        else if (locals.record.owner == qpi.invocator() || qpi.isContractId(qpi.invocator()))
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else if (locals.price > input.maxPrice)
        {
            output.returnCode = QID_ERROR_PRICE_CHANGED;
        }
        else if (locals.record.unbindCount != input.unbindCount)
        {
            output.returnCode = QID_ERROR_ASSETS_CHANGED;
        }
        else if (qpi.invocationReward() < locals.price)
        {
            output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
        }
        else
        {
            locals.roomInput.wallet = qpi.invocator();
            CALL(WalletRoom, locals.roomInput, locals.roomOutput);
            if (!locals.roomOutput.room)
            {
                output.returnCode = QID_ERROR_WALLET_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        // Bound assets move with the name; if they cannot, nothing changes.
        locals.moveInput.nameId = locals.record.nameId;
        locals.moveInput.from = locals.record.owner;
        locals.moveInput.to = qpi.invocator();
        CALL(MoveAssets, locals.moveInput, locals.moveOutput);
        if (!locals.moveOutput.ok)
        {
            output.returnCode = QID_ERROR_ASSET_TRANSFER_FAILED;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        locals.payInput.name = input.name;
        locals.payInput.record = locals.record;
        locals.payInput.buyer = qpi.invocator();
        locals.payInput.price = locals.price;
        CALL(PaySale, locals.payInput, locals.payOutput);
        locals.changeInput.name = input.name;
        locals.changeInput.newOwner = qpi.invocator();
        locals.changeInput.price = locals.price;
        locals.changeInput.reason = QID_REASON_SALE;
        CALL(ChangeOwner, locals.changeInput, locals.changeOutput);
        if (qpi.invocationReward() > locals.price)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.price);
        }
    }

    // The minimum offer is the registration price of a name of this length.
    PUBLIC_PROCEDURE_WITH_LOCALS(MakeOffer)
    {
        output.returnCode = QID_OK;
        // The invocation reward is the offer plus the action fee (a free offer, replaced again and again
        // by a 1 QU higher one, would write the state at no cost).
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        locals.amount = qpi.invocationReward() - locals.fee;
        locals.priceInput.name = input.name;
        CALL(NamePrice, locals.priceInput, locals.priceOutput);
        if (locals.priceOutput.length == 0)
        {
            output.returnCode = QID_ERROR_INVALID_NAME;
        }
        else if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner == qpi.invocator() || qpi.isContractId(qpi.invocator()))
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else if (locals.record.unbindCount != input.unbindCount)
        {
            output.returnCode = QID_ERROR_ASSETS_CHANGED;
        }
        else
        {
            locals.hasPrevious = state.get().offers.get(locals.record.nameId, locals.previous);
            if (locals.amount < locals.priceOutput.price
                || (locals.hasPrevious && locals.amount <= locals.previous.amount))
            {
                output.returnCode = QID_ERROR_OFFER_TOO_LOW;
            }
            else if (!locals.hasPrevious && state.get().offers.population() >= QID_MAX_SIDE_ENTRIES)
            {
                output.returnCode = QID_ERROR_CAPACITY_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        if (locals.hasPrevious)
        {
            state.mut().offerEscrow = state.get().offerEscrow - (uint64)locals.previous.amount;
            qpi.transfer(locals.previous.bidder, locals.previous.amount);
            locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_ENDED, input.name, locals.previous.bidder, qpi.invocator(), locals.previous.amount, QID_OFFER_OUTBID, 0 };
            LOG_INFO(locals.logger);
        }
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        locals.offer.bidder = qpi.invocator();
        locals.offer.amount = locals.amount;
        locals.offer.lastEpoch = (uint64)qpi.epoch() + (uint64)state.get().settings.get(QID_SETTING_OFFER_EPOCHS) - 1;
        // A new offer never ends before the offer it replaces.
        if (locals.hasPrevious && locals.previous.lastEpoch > locals.offer.lastEpoch)
        {
            locals.offer.lastEpoch = locals.previous.lastEpoch;
        }
        state.mut().offers.set(locals.record.nameId, locals.offer);
        state.mut().offerEscrow = state.get().offerEscrow + (uint64)locals.offer.amount;
        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_MADE, input.name, qpi.invocator(), locals.record.owner, locals.offer.amount, locals.offer.lastEpoch, 0 };
        LOG_INFO(locals.logger);
    }

    PUBLIC_PROCEDURE_WITH_LOCALS(CancelOffer)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record) || !state.get().offers.get(locals.record.nameId, locals.offer))
        {
            output.returnCode = QID_ERROR_NO_OFFER;
        }
        else if (locals.offer.bidder != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_BIDDER;
        }
        else if (qpi.invocationReward() < locals.fee)
        {
            output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        state.mut().offers.removeByKey(locals.record.nameId);
        state.mut().offerEscrow = state.get().offerEscrow - (uint64)locals.offer.amount;
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        qpi.transfer(qpi.invocator(), locals.offer.amount + qpi.invocationReward() - locals.fee);
        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_ENDED, input.name, qpi.invocator(), NULL_ID, locals.offer.amount, QID_OFFER_CANCELLED, 0 };
        LOG_INFO(locals.logger);
    }

    PUBLIC_PROCEDURE_WITH_LOCALS(AcceptOffer)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (!state.get().offers.get(locals.record.nameId, locals.offer))
        {
            output.returnCode = QID_ERROR_NO_OFFER;
        }
        else if (qpi.invocationReward() < locals.fee)
        {
            output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
        }
        else
        {
            locals.roomInput.wallet = locals.offer.bidder;
            CALL(WalletRoom, locals.roomInput, locals.roomOutput);
            if (!locals.roomOutput.room)
            {
                output.returnCode = QID_ERROR_WALLET_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        // Bound assets move with the name; if they cannot, nothing changes (the offer stays).
        locals.moveInput.nameId = locals.record.nameId;
        locals.moveInput.from = locals.record.owner;
        locals.moveInput.to = locals.offer.bidder;
        CALL(MoveAssets, locals.moveInput, locals.moveOutput);
        if (!locals.moveOutput.ok)
        {
            output.returnCode = QID_ERROR_ASSET_TRANSFER_FAILED;
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        state.mut().offers.removeByKey(locals.record.nameId);
        state.mut().offerEscrow = state.get().offerEscrow - (uint64)locals.offer.amount;
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_ENDED, input.name, locals.offer.bidder, qpi.invocator(), locals.offer.amount, QID_OFFER_ACCEPTED, 0 };
        LOG_INFO(locals.logger);

        locals.payInput.name = input.name;
        locals.payInput.record = locals.record;
        locals.payInput.buyer = locals.offer.bidder;
        locals.payInput.price = locals.offer.amount;
        CALL(PaySale, locals.payInput, locals.payOutput);
        locals.changeInput.name = input.name;
        locals.changeInput.newOwner = locals.offer.bidder;
        locals.changeInput.price = locals.offer.amount;
        locals.changeInput.reason = QID_REASON_OFFER;
        CALL(ChangeOwner, locals.changeInput, locals.changeOutput);
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
    }

    // Binds free shares of the caller (management rights already given to QID) to one of his names.
    PUBLIC_PROCEDURE_WITH_LOCALS(BindAsset)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (input.amount <= 0 || input.asset.assetName == 0)
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else if (qpi.invocationReward() < locals.fee)
        {
            output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
        }
        else
        {
            locals.managed = qpi.numberOfShares(input.asset, { qpi.invocator(), SELF_INDEX }, { qpi.invocator(), SELF_INDEX });
            locals.boundInput.wallet = qpi.invocator();
            locals.boundInput.asset = input.asset;
            CALL(BoundAmount, locals.boundInput, locals.boundOutput);
            locals.findInput.nameId = locals.record.nameId;
            locals.findInput.asset = input.asset;
            CALL(FindBinding, locals.findInput, locals.findOutput);
            if (locals.managed - locals.boundOutput.amount < input.amount)
            {
                output.returnCode = QID_ERROR_NOT_ENOUGH_FREE_ASSETS;
            }
            else if (locals.findOutput.index == NULL_INDEX && locals.findOutput.count >= QID_MAX_ASSETS_PER_NAME)
            {
                output.returnCode = QID_ERROR_TOO_MANY_ASSETS;
            }
            else if (locals.findOutput.index == NULL_INDEX && state.get().bindings.population() >= QID_MAX_BINDINGS)
            {
                output.returnCode = QID_ERROR_CAPACITY_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        if (locals.findOutput.index == NULL_INDEX)
        {
            locals.binding.asset = input.asset;
            locals.binding.amount = input.amount;
            state.mut().bindings.add(id(locals.record.nameId, 0, 0, 0), locals.binding, 0);
        }
        else
        {
            locals.binding = state.get().bindings.element(locals.findOutput.index);
            locals.binding.amount = locals.binding.amount + input.amount;
            state.mut().bindings.replace(locals.findOutput.index, locals.binding);
        }
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        locals.logger = AssetLogger{ CONTRACT_INDEX, QID_LOG_ASSET_BOUND, input.name, qpi.invocator(), input.asset.issuer, input.asset.assetName, input.amount, 0 };
        LOG_INFO(locals.logger);
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
    }

    // Takes shares from a name. They stay managed by QID as free shares of the owner: they can be bound
    // again or leave QID with TransferShareManagementRights. Action fee, like every owner action (a free
    // action that writes the state could be repeated to drain the fuel of QID). Not while the name is
    // for sale. The current offer of the name is refunded (the bidder saw more).
    PUBLIC_PROCEDURE_WITH_LOCALS(UnbindAsset)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (input.amount <= 0 || input.asset.assetName == 0)
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else if (state.get().listings.contains(locals.record.nameId))
        {
            output.returnCode = QID_ERROR_FOR_SALE;
        }
        else if (qpi.invocationReward() < locals.fee)
        {
            output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
        }
        else
        {
            locals.findInput.nameId = locals.record.nameId;
            locals.findInput.asset = input.asset;
            CALL(FindBinding, locals.findInput, locals.findOutput);
            if (locals.findOutput.index == NULL_INDEX || locals.findOutput.amount < input.amount)
            {
                output.returnCode = QID_ERROR_NOT_BOUND;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;

        if (locals.findOutput.amount == input.amount)
        {
            state.mut().bindings.remove(locals.findOutput.index);
        }
        else
        {
            locals.binding = state.get().bindings.element(locals.findOutput.index);
            locals.binding.amount = locals.binding.amount - input.amount;
            state.mut().bindings.replace(locals.findOutput.index, locals.binding);
        }
        locals.record.unbindCount = locals.record.unbindCount + 1;
        state.mut().names.replace(input.name, locals.record);
        locals.logger = AssetLogger{ CONTRACT_INDEX, QID_LOG_ASSET_UNBOUND, input.name, qpi.invocator(), input.asset.issuer, input.asset.assetName, input.amount, 0 };
        LOG_INFO(locals.logger);

        if (state.get().offers.get(locals.record.nameId, locals.offer))
        {
            state.mut().offers.removeByKey(locals.record.nameId);
            state.mut().offerEscrow = state.get().offerEscrow - (uint64)locals.offer.amount;
            qpi.transfer(locals.offer.bidder, locals.offer.amount);
            locals.offerLogger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_ENDED, input.name, locals.offer.bidder, qpi.invocator(), locals.offer.amount, QID_OFFER_ASSETS_REDUCED, 0 };
            LOG_INFO(locals.offerLogger);
        }
    }

    // Moves the management rights of free shares of the caller (managed by QID, not bound to a name) to
    // another contract, for example back to QX. The whole invocation reward is offered as the fee of that
    // contract; the rest is refunded. On any error nothing changes and everything is refunded.
    PUBLIC_PROCEDURE_WITH_LOCALS(TransferShareManagementRights)
    {
        output.transferredNumberOfShares = 0;
        locals.result = -1;
        if (input.numberOfShares > 0 && input.asset.assetName != 0 && input.newManagingContractIndex != SELF_INDEX
            && input.newManagingContractIndex < 65536)
        {
            locals.managed = qpi.numberOfShares(input.asset, { qpi.invocator(), SELF_INDEX }, { qpi.invocator(), SELF_INDEX });
            locals.boundInput.wallet = qpi.invocator();
            locals.boundInput.asset = input.asset;
            CALL(BoundAmount, locals.boundInput, locals.boundOutput);
            if (locals.managed - locals.boundOutput.amount >= input.numberOfShares)
            {
                locals.result = qpi.releaseShares(input.asset, qpi.invocator(), qpi.invocator(), input.numberOfShares,
                    (uint16)input.newManagingContractIndex, (uint16)input.newManagingContractIndex, qpi.invocationReward());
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

        output.transferredNumberOfShares = input.numberOfShares;
        locals.logger = AssetLogger{ CONTRACT_INDEX, QID_LOG_ASSET_RELEASED, NameKey{ 0, 0 }, qpi.invocator(), input.asset.issuer, input.asset.assetName, input.numberOfShares, 0 };
        LOG_INFO(locals.logger);
        if (qpi.invocationReward() > locals.result)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.result);
        }
    }

    // Sets the price per byte of messages to a name. It stays with the name when the name changes owner.
    PUBLIC_PROCEDURE_WITH_LOCALS(SetMessagePrice)
    {
        output.returnCode = QID_OK;
        locals.fee = state.get().settings.get(QID_SETTING_ACTION_FEE);
        if (!state.get().names.get(input.name, locals.record))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.record.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (input.price < 0 || input.price > QID_MAX_MESSAGE_PRICE
            || (input.price > 0 && input.price < state.get().settings.get(QID_SETTING_MESSAGE_MIN_PRICE)))
        {
            output.returnCode = QID_ERROR_MESSAGE_PRICE;
        }
        else
        {
            if (!state.get().messagePrices.get(locals.record.nameId, locals.current))
            {
                locals.current = 0;
            }
            if (input.price == locals.current)
            {
                output.returnCode = QID_ERROR_NO_CHANGE;
            }
            else if (qpi.invocationReward() < locals.fee)
            {
                output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
            }
            else if (input.price > 0 && locals.current == 0 && state.get().messagePrices.population() >= QID_MAX_SIDE_ENTRIES)
            {
                output.returnCode = QID_ERROR_CAPACITY_FULL;
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        if (input.price == 0)
        {
            state.mut().messagePrices.removeByKey(locals.record.nameId);
        }
        else
        {
            state.mut().messagePrices.set(locals.record.nameId, input.price);
        }
        locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_MESSAGE_PRICE_SET, input.name, qpi.invocator(), NULL_ID, input.price, 0, 0 };
        LOG_INFO(locals.logger);
        qpi.burn(locals.fee); // action fees are burned, never revenue
        state.mut().totalBurned = state.get().totalBurned + (uint64)locals.fee;
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
    }

    // Sends a message from a name of the caller to another name. The length is the number of bytes before
    // the first zero byte; all bytes after it must be zero. Fee = length * price per byte of the receiving name.
    // A part (messageBurn percent, rounded down) is burned, the rest goes to the owner of the receiving name.
    PUBLIC_PROCEDURE_WITH_LOCALS(SendMessage)
    {
        output.returnCode = QID_OK;
        if (qpi.isContractId(qpi.invocator()))
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else if (!state.get().names.get(input.from, locals.fromRecord) || !state.get().names.get(input.to, locals.toRecord))
        {
            output.returnCode = QID_ERROR_NOT_REGISTERED;
        }
        else if (locals.fromRecord.owner != qpi.invocator())
        {
            output.returnCode = QID_ERROR_NOT_OWNER;
        }
        else if (locals.toRecord.owner == qpi.invocator())
        {
            output.returnCode = QID_ERROR_INVALID_INPUT;
        }
        else
        {
            locals.length = 0;
            locals.ended = false;
            locals.valid = true;
            for (locals.i = 0; locals.i < QID_MESSAGE_BYTES; locals.i++)
            {
                if (input.text.get(locals.i) == 0)
                {
                    locals.ended = true;
                }
                else if (locals.ended)
                {
                    locals.valid = false;
                }
                else
                {
                    locals.length = locals.length + 1;
                }
            }
            if (!locals.valid || locals.length == 0 || locals.length > (uint64)state.get().settings.get(QID_SETTING_MESSAGE_MAX_BYTES))
            {
                output.returnCode = QID_ERROR_MESSAGE_LENGTH;
            }
            else
            {
                locals.priceInput.nameId = locals.toRecord.nameId;
                CALL(MessagePrice, locals.priceInput, locals.priceOutput);
                locals.fee = locals.priceOutput.price * (sint64)locals.length;
                if (qpi.invocationReward() < locals.fee)
                {
                    output.returnCode = QID_ERROR_INSUFFICIENT_FUNDS;
                }
            }
        }
        if (output.returnCode != QID_OK)
        {
            if (qpi.invocationReward() > 0)
            {
                qpi.transfer(qpi.invocator(), qpi.invocationReward());
            }
            return;
        }

        locals.burned = (sint64)div((uint128)(uint64)locals.fee * (uint128)(uint64)state.get().settings.get(QID_SETTING_MESSAGE_BURN), (uint128)100ULL).low;
        if (locals.burned > 0)
        {
            qpi.burn(locals.burned);
        }
        if (locals.fee - locals.burned > 0)
        {
            qpi.transfer(locals.toRecord.owner, locals.fee - locals.burned);
        }
        state.mut().totalMessages = state.get().totalMessages + 1;
        state.mut().totalMessageFees = state.get().totalMessageFees + (uint64)locals.fee;
        state.mut().totalMessageBurned = state.get().totalMessageBurned + (uint64)locals.burned;
        locals.logger = MessageLogger{ CONTRACT_INDEX, QID_LOG_MESSAGE, input.from, input.to, qpi.invocator(), locals.toRecord.owner,
            locals.fee, locals.burned, locals.length, 0 };
        LOG_INFO(locals.logger);
        if (qpi.invocationReward() > locals.fee)
        {
            qpi.transfer(qpi.invocator(), qpi.invocationReward() - locals.fee);
        }
    }

    // ======================== SHAREHOLDER PROPOSALS ========================

    IMPLEMENT_FinalizeShareholderStateVarProposals()
    {
        if (input.proposal.data.variableOptions.variable < QID_SH_VAR_COUNT)
        {
            CALL(ApplyBound, input, output);
        }
    }

    typedef FinalizeShareholderProposalSetStateVar_input ApplyBound_input;
    typedef NoData ApplyBound_output;
    struct ApplyBound_locals
    {
        uint64 range;
        sint64 absoluteLower;
        sint64 absoluteUpper;
        ClampSettings_input clampInput;
        ClampSettings_output clampOutput;
    };

    // Values outside the absolute limits are ignored. A bound moved past the other bound moves that one too,
    // so two decisions of the same epoch give the same result in any order.
    // After a bound change the current values are moved into the new bounds.
    PRIVATE_PROCEDURE_WITH_LOCALS(ApplyBound)
    {
        locals.range = input.proposal.data.variableOptions.variable >> 1;
        // Absolute limits, nobody can go beyond them
        if (locals.range == QID_SETTING_BASE_PRICE)
        {
            locals.absoluteLower = 100000LL;
            locals.absoluteUpper = 10000000000LL;
        }
        else if (locals.range == QID_SETTING_MULTIPLIERS)
        {
            locals.absoluteLower = 1;
            locals.absoluteUpper = (sint64)QID_MULTIPLIER_BASE - 1; // 3 digits
        }
        else if (locals.range == QID_SETTING_MAX_ROYALTY || locals.range == QID_SETTING_COMMISSION)
        {
            locals.absoluteLower = 0;
            locals.absoluteUpper = 100;
        }
        else if (locals.range == QID_SETTING_ACTION_FEE)
        {
            locals.absoluteLower = 1;
            locals.absoluteUpper = 10000000LL;
        }
        else if (locals.range == QID_SETTING_NAMES_PER_WALLET)
        {
            locals.absoluteLower = 1;
            locals.absoluteUpper = (sint64)QID_NAMES_PER_WALLET;
        }
        else if (locals.range == QID_SETTING_OFFER_EPOCHS)
        {
            locals.absoluteLower = 2;
            locals.absoluteUpper = 12;
        }
        else if (locals.range == QID_SETTING_MESSAGE_MIN_PRICE)
        {
            locals.absoluteLower = 10;
            locals.absoluteUpper = QID_MAX_MESSAGE_PRICE;
        }
        else if (locals.range == QID_SETTING_MESSAGE_BURN)
        {
            locals.absoluteLower = 0;
            locals.absoluteUpper = 100;
        }
        else
        {
            locals.absoluteLower = 16;
            locals.absoluteUpper = (sint64)QID_MESSAGE_BYTES;
        }
        if (input.acceptedValue < locals.absoluteLower || input.acceptedValue > locals.absoluteUpper)
        {
            return;
        }

        // Values are written only if they change (every write marks the state for a new digest).
        if ((input.proposal.data.variableOptions.variable & 1ULL) == 0)
        {
            if (state.get().lowerBounds.get(locals.range) != input.acceptedValue)
            {
                state.mut().lowerBounds.set(locals.range, input.acceptedValue);
            }
            if (state.get().upperBounds.get(locals.range) < input.acceptedValue)
            {
                state.mut().upperBounds.set(locals.range, input.acceptedValue);
            }
        }
        else
        {
            if (state.get().upperBounds.get(locals.range) != input.acceptedValue)
            {
                state.mut().upperBounds.set(locals.range, input.acceptedValue);
            }
            if (state.get().lowerBounds.get(locals.range) > input.acceptedValue)
            {
                state.mut().lowerBounds.set(locals.range, input.acceptedValue);
            }
        }
        CALL(ClampSettings, locals.clampInput, locals.clampOutput);
    }

    IMPLEMENT_DEFAULT_SHAREHOLDER_PROPOSAL_VOTING(QID_SH_VAR_COUNT, QID_SHAREHOLDER_PROPOSAL_FEE)

    // ======================== REGISTRATION ========================

    REGISTER_USER_FUNCTIONS_AND_PROCEDURES()
    {
        REGISTER_USER_FUNCTION(GetInfo, 1);
        REGISTER_USER_FUNCTION(GetName, 2);
        REGISTER_USER_FUNCTION(GetNamesOf, 3);
        REGISTER_USER_FUNCTION(GetListings, 4);
        REGISTER_USER_FUNCTION(GetOffers, 5);
        REGISTER_USER_FUNCTION(GetNames, 6);
        REGISTER_USER_FUNCTION(GetNameById, 7);
        REGISTER_USER_FUNCTION(GetNameAssets, 8);
        REGISTER_USER_FUNCTION(GetFreeAssets, 9);

        REGISTER_USER_PROCEDURE(RegisterName, 1);
        REGISTER_USER_PROCEDURE(TransferName, 2);
        REGISTER_USER_PROCEDURE(SetSalePrice, 3);
        REGISTER_USER_PROCEDURE(BuyName, 4);
        REGISTER_USER_PROCEDURE(MakeOffer, 5);
        REGISTER_USER_PROCEDURE(CancelOffer, 6);
        REGISTER_USER_PROCEDURE(AcceptOffer, 7);
        REGISTER_USER_PROCEDURE(BindAsset, 8);
        REGISTER_USER_PROCEDURE(UnbindAsset, 9);
        REGISTER_USER_PROCEDURE(TransferShareManagementRights, 10);
        REGISTER_USER_PROCEDURE(SetMessagePrice, 11);
        REGISTER_USER_PROCEDURE(SendMessage, 12);

        REGISTER_SHAREHOLDER_PROPOSAL_VOTING();
    }

    // ======================== SYSTEM PROCEDURES ========================

    INITIALIZE()
    {
        state.mut().settings.set(QID_SETTING_BASE_PRICE, 10000000LL);
        state.mut().settings.set(QID_SETTING_MULTIPLIERS, 100075050025005001LL);
        state.mut().multipliers.set(0, 100);
        state.mut().multipliers.set(1, 75);
        state.mut().multipliers.set(2, 50);
        state.mut().multipliers.set(3, 25);
        state.mut().multipliers.set(4, 5);
        state.mut().multipliers.set(5, 1);
        state.mut().settings.set(QID_SETTING_MAX_ROYALTY, 50);
        state.mut().settings.set(QID_SETTING_COMMISSION, 25);
        state.mut().settings.set(QID_SETTING_ACTION_FEE, 100);
        state.mut().settings.set(QID_SETTING_NAMES_PER_WALLET, 8);
        state.mut().settings.set(QID_SETTING_OFFER_EPOCHS, 4);
        state.mut().settings.set(QID_SETTING_MESSAGE_MIN_PRICE, 100);
        state.mut().settings.set(QID_SETTING_MESSAGE_BURN, 10);
        state.mut().settings.set(QID_SETTING_MESSAGE_MAX_BYTES, 256);

        state.mut().lowerBounds.set(QID_SETTING_BASE_PRICE, 1000000LL);
        state.mut().upperBounds.set(QID_SETTING_BASE_PRICE, 100000000LL);
        state.mut().lowerBounds.set(QID_SETTING_MULTIPLIERS, 1);
        state.mut().upperBounds.set(QID_SETTING_MULTIPLIERS, 200);
        state.mut().lowerBounds.set(QID_SETTING_MAX_ROYALTY, 0);
        state.mut().upperBounds.set(QID_SETTING_MAX_ROYALTY, 100);
        state.mut().lowerBounds.set(QID_SETTING_COMMISSION, 0);
        state.mut().upperBounds.set(QID_SETTING_COMMISSION, 50);
        state.mut().lowerBounds.set(QID_SETTING_ACTION_FEE, 100);
        state.mut().upperBounds.set(QID_SETTING_ACTION_FEE, 100000LL);
        state.mut().lowerBounds.set(QID_SETTING_NAMES_PER_WALLET, 1);
        state.mut().upperBounds.set(QID_SETTING_NAMES_PER_WALLET, (sint64)QID_NAMES_PER_WALLET);
        state.mut().lowerBounds.set(QID_SETTING_OFFER_EPOCHS, 2);
        state.mut().upperBounds.set(QID_SETTING_OFFER_EPOCHS, 12);
        state.mut().lowerBounds.set(QID_SETTING_MESSAGE_MIN_PRICE, 100);
        state.mut().upperBounds.set(QID_SETTING_MESSAGE_MIN_PRICE, 100000LL);
        state.mut().lowerBounds.set(QID_SETTING_MESSAGE_BURN, 5);
        state.mut().upperBounds.set(QID_SETTING_MESSAGE_BURN, 50);
        state.mut().lowerBounds.set(QID_SETTING_MESSAGE_MAX_BYTES, 128);
        state.mut().upperBounds.set(QID_SETTING_MESSAGE_MAX_BYTES, (sint64)QID_MESSAGE_BYTES);
    }

    struct BEGIN_EPOCH_locals
    {
        SyncDaoSetting_input syncInput;
        SyncDaoSetting_output syncOutput;
    };

    BEGIN_EPOCH_WITH_LOCALS()
    {
        for (locals.syncInput.settingNumber = 0; locals.syncInput.settingNumber < QID_SETTING_COUNT; locals.syncInput.settingNumber++)
        {
            CALL(SyncDaoSetting, locals.syncInput, locals.syncOutput);
        }
    }

    struct END_EPOCH_locals
    {
        sint64 idx;
        Offer offer;
        NameLogger logger;

        Entity entity;
        sint64 balance;
        uint64 revenue;
        uint64 toShareholders;
        uint64 toDao;
        uint64 shareholderPart;
        uint64 daoPart;
        uint64 perShare;
        DistributionLogger distributionLogger;
    };

    END_EPOCH_WITH_LOCALS()
    {
        // ---- Shareholder proposals (bounds) ----
        CALL(FinalizeShareholderStateVarProposals, input, output);

        // ---- Expired offers are refunded ----
        for (locals.idx = state.get().offers.nextElementIndex(NULL_INDEX);
             locals.idx != NULL_INDEX;
             locals.idx = state.get().offers.nextElementIndex(locals.idx))
        {
            locals.offer = state.get().offers.value(locals.idx);
            if (locals.offer.lastEpoch > (uint64)qpi.epoch())
            {
                continue;
            }
            locals.logger = NameLogger{ CONTRACT_INDEX, QID_LOG_OFFER_ENDED, state.get().nameById.get(state.get().offers.key(locals.idx)),
                locals.offer.bidder, NULL_ID, locals.offer.amount, QID_OFFER_EXPIRED, 0 };
            state.mut().offers.removeByIndex(locals.idx);
            state.mut().offerEscrow = state.get().offerEscrow - (uint64)locals.offer.amount;
            qpi.transfer(locals.offer.bidder, locals.offer.amount);
            LOG_INFO(locals.logger);
        }

        // ---- Revenue: QU balance that is not escrow ----
        qpi.getEntity(SELF, locals.entity);
        locals.balance = locals.entity.incomingAmount - locals.entity.outgoingAmount - (sint64)state.get().offerEscrow;
        if (locals.balance > 0)
        {
            locals.revenue = (uint64)locals.balance;
            locals.toShareholders = 0;
            locals.toDao = 0;
            locals.shareholderPart = div((uint128)(uint64)locals.balance * (uint128)QID_SHAREHOLDER_PERCENT, (uint128)100ULL).low;
            locals.daoPart = div((uint128)(uint64)locals.balance * (uint128)QID_DAO_PERCENT, (uint128)100ULL).low;

            locals.perShare = div(locals.shareholderPart, (uint64)NUMBER_OF_COMPUTORS);
            if (locals.perShare > 0)
            {
                if (qpi.distributeDividends((sint64)locals.perShare))
                {
                    // Only what left the contract counts: the dividend of shares owned by QID itself comes back
                    // to the balance and is burned below.
                    qpi.getEntity(SELF, locals.entity);
                    locals.toShareholders = locals.revenue
                        - (uint64)(locals.entity.incomingAmount - locals.entity.outgoingAmount - (sint64)state.get().offerEscrow);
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
            locals.balance = locals.entity.incomingAmount - locals.entity.outgoingAmount - (sint64)state.get().offerEscrow;
            if (locals.balance > 0)
            {
                qpi.burn(locals.balance);
                state.mut().totalBurned = state.get().totalBurned + (uint64)locals.balance;
            }
            else
            {
                locals.balance = 0;
            }

            locals.distributionLogger = DistributionLogger{ CONTRACT_INDEX, QID_LOG_DISTRIBUTION, locals.revenue, locals.toShareholders,
                locals.toDao, (uint64)locals.balance, 0 };
            LOG_INFO(locals.distributionLogger);
        }

        // Names are never removed. The other maps are touched only if they need cleanup
        // (every write marks the state for a new digest).
        if (state.get().wallets.needsCleanup())
        {
            state.mut().wallets.cleanup();
        }
        if (state.get().listings.needsCleanup())
        {
            state.mut().listings.cleanup();
        }
        if (state.get().messagePrices.needsCleanup())
        {
            state.mut().messagePrices.cleanup();
        }
        if (state.get().bindings.needsCleanup())
        {
            state.mut().bindings.cleanup();
        }
        if (state.get().offers.needsCleanup())
        {
            state.mut().offers.cleanup();
        }
    }

    // Management rights of any asset are accepted from any contract (normally QX) for the owner's own shares.
    // They are bound to a name with BindAsset or moved on with TransferShareManagementRights.
    PRE_ACQUIRE_SHARES()
    {
        output.requestedFee = 0;
        output.allowTransfer = (input.owner == input.possessor && input.numberOfShares > 0 && !qpi.isContractId(input.owner));
    }
};
