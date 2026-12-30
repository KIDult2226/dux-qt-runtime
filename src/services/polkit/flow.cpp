#include "flow.hpp"
#include <utility>

#include <qlist.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qobjectdefs.h>
#include <qpointer.h>
#include <qproperty.h>
#include <qqmlinfo.h>
#include <qtmetamacros.h>

#include "../../core/logcat.hpp"
#include "identity.hpp"
#include "qml.hpp"
#include "session.hpp"

namespace {
QS_LOGGING_CATEGORY(logPolkitState, "quickshell.service.polkit.state", QtWarningMsg);
}

namespace qs::service::polkit {
AuthFlow::AuthFlow(AuthRequest* request, QList<Identity*>&& identities, QObject* parent)
    : QObject(parent)
    , mRequest(request)
    , mIdentities(std::move(identities))
    , bSelectedIdentity(this->mIdentities.isEmpty() ? nullptr : this->mIdentities.first()) {
	// We reject auth requests with no identities before a flow is created.
	// This should never happen.
	if (!this->bSelectedIdentity.value())
		qCFatal(logPolkitState) << "AuthFlow created with no valid identities!";

	for (auto* identity: this->mIdentities) {
		identity->setParent(this);
	}

	this->setupSession();
}

AuthFlow::~AuthFlow() { delete this->mRequest; };

void AuthFlow::setSelectedIdentity(Identity* identity) {
	if (this->answered || this->bSelectedIdentity.value() == identity) return;
	if (!identity) {
		qmlWarning(this) << "Cannot set selected identity to null.";
		return;
	}

	// Null once a handler has started another session.
	const QPointer<Session> session = this->currentSession;
	this->bSelectedIdentity = identity;
	if (!session || this->answered) return;

	// Cancelling reports a failed attempt, which would start another session.
	QObject::disconnect(session, nullptr, this, nullptr);
	session->cancel();

	// The open prompt is for the password of the other user.
	Qt::beginPropertyUpdateGroup();
	this->bIsResponseRequired = false;
	this->bInputPrompt = QString();
	this->bResponseVisible = false;
	Qt::endPropertyUpdateGroup();

	if (session && !this->answered) this->setupSession();
}

void AuthFlow::submit(const QString& value) {
	if (!this->currentSession || this->answered) return;

	qCDebug(logPolkitState) << "submitting response to authentication request";

	this->currentSession->respond(value);

	Qt::beginPropertyUpdateGroup();
	this->bIsResponseRequired = false;
	this->bInputPrompt = QString();
	this->bResponseVisible = false;
	Qt::endPropertyUpdateGroup();
}

void AuthFlow::cancelFromAgent() {
	this->cancel("Authentication request cancelled by agent.", true);
}

void AuthFlow::cancelAuthenticationRequest() {
	this->cancel("Authentication request cancelled by user.", false);
}

void AuthFlow::cancel(const QString& reason, bool fromAgent) {
	if (!this->currentSession || this->answered) return;

	qCDebug(logPolkitState) << "cancelling authentication request:" << reason;

	this->answered = true;
	this->currentSession->cancel();
	this->mRequest->cancel(reason);

	const QPointer<AuthFlow> self(this);
	this->bIsCancelled = true;
	if (self && fromAgent) emit this->authenticationRequestCancelled();
	if (self) this->bIsCompleted = true;
}

void AuthFlow::setupSession() {
	delete this->currentSession;

	qCDebug(logPolkitState) << "setting up session for identity"
	                        << this->bSelectedIdentity.value()->name();

	this->currentSession = new Session(
	    this->bSelectedIdentity.value()->polkitIdentity.get(),
	    this->mRequest->cookie,
	    this
	);
	QObject::connect(this->currentSession, &Session::request, this, &AuthFlow::request);
	QObject::connect(this->currentSession, &Session::completed, this, &AuthFlow::completed);
	QObject::connect(this->currentSession, &Session::showError, this, &AuthFlow::showError);
	QObject::connect(this->currentSession, &Session::showInfo, this, &AuthFlow::showInfo);

	this->sessionAsked = false;
	this->sessionAge.invalidate();
	this->currentSession->initiate();
	this->sessionAge.start();
}

void AuthFlow::giveUp() {
	if (this->answered) return;

	qCWarning(
	    logPolkitState
	) << "cannot authenticate, as the session ended before it asked for anything";

	this->answered = true;
	this->mRequest->cancel("Could not start authentication.");

	const QPointer<AuthFlow> self(this);
	this->bFailed = true;
	if (self) this->bIsCompleted = true;
}

void AuthFlow::request(const QString& message, bool echo) {
	this->sessionAsked = true;

	Qt::beginPropertyUpdateGroup();
	this->bIsResponseRequired = true;
	this->bInputPrompt = message;
	this->bResponseVisible = echo;
	Qt::endPropertyUpdateGroup();
}

void AuthFlow::completed(bool gainedAuthorization) {
	// Cancelling ends the session as well.
	if (this->answered) return;

	qCDebug(logPolkitState) << "authentication session completed, gainedAuthorization ="
	                        << gainedAuthorization;

	if (gainedAuthorization) {
		this->answered = true;
		this->mRequest->complete();

		// Completing comes last, as it brings up the next request.
		const QPointer<AuthFlow> self(this);
		this->bIsSuccessful = true;
		if (self) emit this->authenticationSucceeded();
		if (self) this->bIsCompleted = true;
	} else if (!this->sessionAsked
	           && (!this->sessionAge.isValid() || this->sessionAge.elapsed() < 1000))
	{
		// It failed at once, and another session would as well. One that took longer may have waited
		// for a finger or a security key. This one may have been started by the constructor, so wait
		// until the agent knows this flow.
		QMetaObject::invokeMethod(
		    this->currentSession,
		    [this]() { this->giveUp(); },
		    Qt::QueuedConnection
		);
	} else {
		// Null once a handler has started another session.
		const QPointer<Session> session = this->currentSession;
		this->bFailed = true;
		emit this->authenticationFailed();

		if (session && !this->answered) this->setupSession();
	}
}

void AuthFlow::showError(const QString& message) {
	Qt::beginPropertyUpdateGroup();
	this->bSupplementaryMessage = message;
	this->bSupplementaryIsError = true;
	Qt::endPropertyUpdateGroup();
}

void AuthFlow::showInfo(const QString& message) {
	Qt::beginPropertyUpdateGroup();
	this->bSupplementaryMessage = message;
	this->bSupplementaryIsError = false;
	Qt::endPropertyUpdateGroup();
}
} // namespace qs::service::polkit
