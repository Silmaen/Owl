/**
 * @file SharedLog.cpp
 * @author Silmaen
 * @date 02/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "platform/AndroidApp.h"

#include <android/log.h>
#include <android_native_app_glue.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <jni.h>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace owl::platform::android {

namespace {

constexpr const char* g_logTag = "Owl";
constexpr const char* g_downloadFolder = "Download/Owl";

// A JNI local reference, released at the end of the scope.
class LocalRef final {
public:
	LocalRef(const LocalRef&) = delete;

	LocalRef(LocalRef&&) = delete;

	auto operator=(const LocalRef&) -> LocalRef& = delete;

	auto operator=(LocalRef&&) -> LocalRef& = delete;

	LocalRef(JNIEnv* iEnv, const jobject iRef) : mp_env{iEnv}, m_ref{iRef} {}

	~LocalRef() {
		if (m_ref != nullptr)
			mp_env->DeleteLocalRef(m_ref);
	}

	[[nodiscard]] auto get() const -> jobject { return m_ref; }

	[[nodiscard]] explicit operator bool() const { return m_ref != nullptr; }

private:
	JNIEnv* mp_env;
	jobject m_ref;
};

auto failed(JNIEnv* iEnv, const char* iStep) -> bool {
	if (iEnv->ExceptionCheck() != JNI_TRUE)
		return false;
	iEnv->ExceptionClear();
	__android_log_print(ANDROID_LOG_WARN, g_logTag, "Shared log: %s raised an exception.", iStep);
	return true;
}

auto timeStamp(const std::time_t iTime) -> std::string {
	std::tm local{};
	localtime_r(&iTime, &local);
	std::array<char, 32> text{};
	const auto length = std::strftime(text.data(), text.size(), "%Y%m%d_%H%M%S", &local);
	return std::string{text.data(), length};
}

auto readFile(const std::filesystem::path& iFile) -> std::vector<char> {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Creates the MediaStore entry in Download/Owl once (`ioUri` then holds a global reference) and rewrites it whole.
auto exportToDownloads(JNIEnv* iEnv, const jobject iActivity, jobject& ioUri, const std::string& iName,
					   const std::vector<char>& iData) -> bool {
	const LocalRef activityClass{iEnv, iEnv->GetObjectClass(iActivity)};
	const jmethodID getResolver = iEnv->GetMethodID(static_cast<jclass>(activityClass.get()), "getContentResolver",
													"()Landroid/content/ContentResolver;");
	if (getResolver == nullptr || failed(iEnv, "getContentResolver"))
		return false;
	const LocalRef resolver{iEnv, iEnv->CallObjectMethod(iActivity, getResolver)};
	if (!resolver || failed(iEnv, "ContentResolver"))
		return false;
	const LocalRef resolverClass{iEnv, iEnv->GetObjectClass(resolver.get())};

	if (ioUri == nullptr) {
		const LocalRef valuesClass{iEnv, iEnv->FindClass("android/content/ContentValues")};
		if (!valuesClass || failed(iEnv, "ContentValues"))
			return false;
		const auto valuesClassRef = static_cast<jclass>(valuesClass.get());
		const jmethodID construct = iEnv->GetMethodID(valuesClassRef, "<init>", "()V");
		const jmethodID put = iEnv->GetMethodID(valuesClassRef, "put", "(Ljava/lang/String;Ljava/lang/String;)V");
		if (construct == nullptr || put == nullptr || failed(iEnv, "ContentValues methods"))
			return false;
		const LocalRef values{iEnv, iEnv->NewObject(valuesClassRef, construct)};
		const auto putString = [&](const char* iKey, const char* iValue) -> void {
			const LocalRef key{iEnv, iEnv->NewStringUTF(iKey)};
			const LocalRef value{iEnv, iEnv->NewStringUTF(iValue)};
			iEnv->CallVoidMethod(values.get(), put, key.get(), value.get());
		};
		putString("_display_name", iName.c_str());
		putString("mime_type", "text/plain");
		putString("relative_path", g_downloadFolder);

		const LocalRef downloads{iEnv, iEnv->FindClass("android/provider/MediaStore$Downloads")};
		if (!downloads || failed(iEnv, "MediaStore.Downloads"))
			return false;
		const jfieldID collectionField = iEnv->GetStaticFieldID(static_cast<jclass>(downloads.get()),
																"EXTERNAL_CONTENT_URI", "Landroid/net/Uri;");
		if (collectionField == nullptr || failed(iEnv, "EXTERNAL_CONTENT_URI"))
			return false;
		const LocalRef collection{iEnv,
								  iEnv->GetStaticObjectField(static_cast<jclass>(downloads.get()), collectionField)};
		const jmethodID insert =
				iEnv->GetMethodID(static_cast<jclass>(resolverClass.get()), "insert",
								  "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;");
		if (insert == nullptr || failed(iEnv, "insert"))
			return false;
		const LocalRef created{iEnv, iEnv->CallObjectMethod(resolver.get(), insert, collection.get(), values.get())};
		if (!created || failed(iEnv, "insert into Downloads"))
			return false;
		ioUri = iEnv->NewGlobalRef(created.get());
	}

	const jmethodID open = iEnv->GetMethodID(static_cast<jclass>(resolverClass.get()), "openOutputStream",
											 "(Landroid/net/Uri;Ljava/lang/String;)Ljava/io/OutputStream;");
	if (open == nullptr || failed(iEnv, "openOutputStream"))
		return false;
	const LocalRef mode{iEnv, iEnv->NewStringUTF("wt")};
	const LocalRef stream{iEnv, iEnv->CallObjectMethod(resolver.get(), open, ioUri, mode.get())};
	if (!stream || failed(iEnv, "open the Downloads entry"))
		return false;
	const LocalRef streamClass{iEnv, iEnv->GetObjectClass(stream.get())};
	const jmethodID write = iEnv->GetMethodID(static_cast<jclass>(streamClass.get()), "write", "([B)V");
	const jmethodID close = iEnv->GetMethodID(static_cast<jclass>(streamClass.get()), "close", "()V");
	if (write == nullptr || close == nullptr || failed(iEnv, "OutputStream methods"))
		return false;
	const LocalRef bytes{iEnv, iEnv->NewByteArray(static_cast<jsize>(iData.size()))};
	if (!bytes || failed(iEnv, "NewByteArray"))
		return false;
	iEnv->SetByteArrayRegion(static_cast<jbyteArray>(bytes.get()), 0, static_cast<jsize>(iData.size()),
							 reinterpret_cast<const jbyte*>(iData.data()));
	iEnv->CallVoidMethod(stream.get(), write, bytes.get());
	const bool written = !failed(iEnv, "write");
	iEnv->CallVoidMethod(stream.get(), close);
	return !failed(iEnv, "close") && written;
}

auto fileTime(const std::filesystem::path& iFile) -> std::time_t {
	std::error_code error;
	const auto written = std::filesystem::last_write_time(iFile, error);
	if (error)
		return std::time(nullptr);
	const auto elapsed = written - std::filesystem::file_time_type::clock::now();
	return std::time(nullptr) +
		   static_cast<std::time_t>(std::chrono::duration_cast<std::chrono::seconds>(elapsed).count());
}

void runExport(const std::filesystem::path& iLive, const std::filesystem::path& iPrevious) {
	android_app* app = getApp();
	if (app == nullptr || app->activity == nullptr)
		return;
	JavaVM* vm = app->activity->vm;
	JNIEnv* env = nullptr;
	if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
		return;
	const jobject activity = app->activity->clazz;
	std::error_code error;
	if (std::filesystem::file_size(iPrevious, error) > 0 && !error) {
		jobject previousUri = nullptr;
		if (exportToDownloads(env, activity, previousUri, "OwlPrevious_" + timeStamp(fileTime(iPrevious)) + ".log",
							  readFile(iPrevious)))
			__android_log_print(ANDROID_LOG_INFO, g_logTag, "Shared log: the previous run is in %s.", g_downloadFolder);
		if (previousUri != nullptr)
			env->DeleteGlobalRef(previousUri);
	}
	const std::string liveName = "Owl_" + timeStamp(std::time(nullptr)) + ".log";
	jobject liveUri = nullptr;
	std::uintmax_t exportedSize = 0;
	bool last = false;
	while (!last) {
		std::this_thread::sleep_for(std::chrono::seconds(1));
		app = getApp();
		last = app == nullptr || app->destroyRequested != 0;
		const auto size = std::filesystem::file_size(iLive, error);
		if (error || (size == exportedSize && !last))
			continue;
		if (exportToDownloads(env, activity, liveUri, liveName, readFile(iLive)))
			exportedSize = size;
	}
	if (liveUri != nullptr)
		env->DeleteGlobalRef(liveUri);
	vm->DetachCurrentThread();
}

}// namespace

void startSharedLogExport(const std::filesystem::path& iLive, const std::filesystem::path& iPrevious) {
	static std::atomic<bool> started{false};
	if (started.exchange(true))
		return;
	std::thread(runExport, iLive, iPrevious).detach();
}

}// namespace owl::platform::android
