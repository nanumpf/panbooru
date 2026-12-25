#pragma once

#include "backend/backend.h"
#include "backend/lookup/lookupimage.h"
#include "backend/lookup/saucenaoclient.h"

#include <QImage>
#include <QJsonObject>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>

namespace panbooru::backend
{

/// "Find on Gelbooru" (docs/superpowers/specs/2026-12-22-find-on-gelbooru-design.md): from an
/// image to its Gelbooru post, first by the exact file, then through SauceNAO. One lookup at a
/// time; a new one replaces the running one. Nothing of a lookup is stored.
///
/// The image leaves the computer only in `sendImage`, reached only when Gelbooru answered that it
/// has no such file (or there is no file to ask about) and a key is saved.
///
/// A post safe mode hides ends as `NoMatch`, like any other miss. A change of safe mode ends the
/// lookup.
class ImageLookupService : public Service
{
    Q_OBJECT
public:
    /// From here on a single match is opened at once. Measured: the right post of a re-encoded
    /// image has 89 % or more, wrong ones 66 % or less.
    static constexpr double kStrong = 85;
    static constexpr int kShownMatches = 4;
    /// Loaded from Gelbooru, since hidden and deleted ones drop out; as many as SauceNAO sends.
    static constexpr int kLoadedMatches = 8;

    enum class State {
        Idle,
        CheckingGelbooru, ///< also while the file is read
        AskingSauceNao,   ///< also while its matches are loaded
        Matches,
        NoMatch,
        NoMatchVideo, ///< only the exact file of a video can be found
        NoKey,
        KeyUnreadable, ///< the keychain refused
        ShortLimit,    ///< `Status::waitMs`
        DailyLimit,
        KeyRefused,
        SauceNaoUnreachable,
        Failed, ///< a booru, `Status::message`
        Unreadable,
        TooLarge,
    };
    struct Match {
        QJsonObject post; ///< as SourceService::postById gives it
        double similarity = 0;
    };
    struct Status {
        State state = State::Idle;
        QString message;           ///< Failed: a sentence without its full stop
        qint64 waitMs = 0;         ///< ShortLimit
        bool exactChecked = false; ///< Gelbooru was asked for the file and doesn't have it
        bool video = false;
        QImage picture; ///< what is looked up; null until it is known, for a video or too large
        QList<Match> matches; ///< best first
    };
    /// A post of another booru, as its tile knows it.
    struct PostSource {
        QString md5; ///< as that booru gave it; may be empty
        QString fileRef;    ///< of its file
        QString pictureRef; ///< of the picture to send and show; empty: `fileRef`
        bool video = false;
    };

    explicit ImageLookupService(Backend &backend);
    ~ImageLookupService() override;
    void start() override;
    void stop() override;

    void lookUpFile(const QString &path);
    /// An image without a file (the clipboard): there is no md5 to ask for.
    void lookUpImage(const QImage &image);
    void lookUpPost(const PostSource &post);
    /// Repeats the step that failed; matches SauceNAO already gave are not asked for again.
    void retry();
    /// Ends the lookup, an upload under way included, and forgets it.
    void cancel();

    const Status &status() const { return m_status; }
    bool running() const;

    // ---- the key ----
    struct KeyStatus {
        bool saved = false;
        bool unreadable = false;
        int searchesLeft = -1; ///< today, as the last reply said; -1 unknown
    };
    KeyStatus keyStatus() const;
    /// Reads the key when it was not read yet; `keyChanged` follows. With `retry` also when the
    /// keychain refused before (it may ask again).
    void refreshKey(bool retry = false);
    /// BAD_REQUEST for something that can't be a key, SECRET_UNAVAILABLE when it can't be stored.
    /// The key is not tried: that could use up a search.
    void saveKey(const QString &key, Reply reply);
    void removeKey(Reply reply);

signals:
    void changed();
    /// The one match: open the post with this key. The lookup is over (Idle).
    void found(const QString &postKey);
    void keyChanged();

private:
    enum class Step { None, Exact, SauceNao, Matches, Picture };
    using Prepared = std::function<void(const LookupImage &)>;

    /// Ends the running lookup and starts counting a new one.
    void begin();
    /// Whether the lookup `run` is still the current one.
    bool current(quint64 run) const { return run == m_run; }
    void set(State state, const QString &message = {});
    void fail(Step step, State state, const QString &message = {});
    /// Runs `work` off the GUI thread, then `then` unless the lookup is over.
    void prepare(std::function<LookupImage(const std::atomic_bool &)> work, Prepared then);

    void checkGelbooru();
    void openExact(const QString &postId);
    /// Gelbooru doesn't have the file.
    void afterExactMiss();
    void loadPostPicture();
    void sendImage(const QString &key);
    void answered(const SauceNaoReply &reply);
    void loadMatches();
    void decide(QList<Match> matches);
    void open(const QString &postKey);

    SauceNaoClient m_client;
    QThreadPool m_pool;
    quint64 m_run = 0;
    std::shared_ptr<std::atomic_bool> m_cancelled = std::make_shared<std::atomic_bool>(false);
    std::function<void()> m_abortUpload;
    Status m_status;
    Step m_failed = Step::None;
    QString m_md5;
    bool m_tooLarge = false;
    bool m_keepHere = false; ///< Gelbooru has the file, hidden or deleted: never send the image
    PostSource m_post; ///< of a tile; empty for a file or a pasted image
    quint64 m_pictureRequest = 0;
    QList<SauceNaoReply::Match> m_candidates;
    int m_searchesLeft = -1;
};

} // namespace panbooru::backend
