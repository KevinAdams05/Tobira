/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "RdpClipboard.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <utime.h>

#include <algorithm>
#include <chrono>

#include <freerdp/utils/cliprdr_utils.h>
#include <winpr/shell.h>
#include <winpr/user.h>

static const uint32_t kOurFileFormat = 0xc0f1;
static const char* kFileListName = "FileGroupDescriptorW";
static const char* kFileContentsName = "FileContents";
static const uint32_t kPartSize = 1 << 20;
static const uint32_t kMaxServed = 8 << 20;
static const int kPartTimeout = 60000;
static const int kDataTimeout = 15000;
// Windows refuses a request while another program holds the clipboard.
static const int kRetryDelays[] = { 250, 500, 1000 };


static int64_t
Now()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}


RdpClipboard::RdpClipboard(RdpSession& session, bool text, bool files)
	:
	fSession(session),
	fShareText(text),
	fShareFiles(files),
	fChannel(NULL),
	fReady(false),
	fServerFlags(0),
	fOffersText(false),
	fGeneration(0),
	fRequested(0),
	fRequestGeneration(0),
	fRequestAttempt(0),
	fRequestTime(0),
	fFileFormat(0),
	fOffer(0),
	fNextStream(1),
	fNextRequest(1),
	fLastProgress(0)
{
}


RdpClipboard::~RdpClipboard()
{
	if (fDownload != NULL)
		_CloseFile();
}


void
RdpClipboard::Attach(CliprdrClientContext* channel)
{
	{
		std::lock_guard<std::mutex> lock(fLock);
		fChannel = channel;
		fReady = false;
		fServerFlags = 0;
		fRequested = 0;
	}
	channel->custom = this;
	channel->MonitorReady = _MonitorReady;
	channel->ServerCapabilities = _Capabilities;
	channel->ServerFormatList = _FormatList;
	channel->ServerFormatListResponse = _FormatListResponse;
	channel->ServerFormatDataRequest = _DataRequest;
	channel->ServerFormatDataResponse = _DataResponse;
	channel->ServerFileContentsRequest = _ContentsRequest;
	channel->ServerFileContentsResponse = _ContentsResponse;
}


void
RdpClipboard::Detach()
{
	std::lock_guard<std::mutex> lock(fLock);
	if (fChannel != NULL)
		fChannel->custom = NULL;
	fChannel = NULL;
	fReady = false;
}


// #pragma mark - this side's clipboard


void
RdpClipboard::OfferText(const std::string& text)
{
	{
		std::lock_guard<std::mutex> lock(fLock);
		fOffersText = fShareText;
		fText = fShareText ? text : std::string();
		fFiles.reset();
	}
	_Announce();
}


void
RdpClipboard::OfferFiles(const std::vector<std::string>& paths)
{
	if (!fShareFiles)
		return;
	auto files = std::make_shared<std::vector<LocalFile>>();
	std::string error;
	bool ok = CollectFiles(paths, *files, error);
	{
		std::lock_guard<std::mutex> lock(fLock);
		if (ok && (fServerFlags & CB_HUGE_FILE_SUPPORT_ENABLED) == 0 && fReady) {
			for (const LocalFile& file : *files) {
				if (file.size >= 0x80000000ULL) {
					ok = false;
					error = "The remote computer cannot take files over 2 GB.";
				}
			}
		}
		fOffersText = false;
		fText.clear();
		fFiles.reset();
		if (ok && !files->empty())
			fFiles = files;
	}
	_Announce();
	if (!ok)
		fSession.fListener.SessionClipboardError(error);
}


void
RdpClipboard::OfferNothing()
{
	{
		std::lock_guard<std::mutex> lock(fLock);
		fOffersText = false;
		fText.clear();
		fFiles.reset();
	}
	_Announce();
}


void
RdpClipboard::_Announce()
{
	CliprdrClientContext* channel;
	CLIPRDR_FORMAT formats[2] = {};
	CLIPRDR_FORMAT_LIST list = {};
	{
		std::lock_guard<std::mutex> lock(fLock);
		if (!fReady)
			return;
		channel = fChannel;
		if (fFiles != NULL && (fServerFlags & CB_STREAM_FILECLIP_ENABLED) != 0) {
			formats[0].formatId = kOurFileFormat;
			formats[0].formatName = (char*)kFileListName;
			formats[1].formatId = kOurFileFormat + 1;
			formats[1].formatName = (char*)kFileContentsName;
			list.numFormats = 2;
		} else if (fOffersText) {
			formats[0].formatId = CF_UNICODETEXT;
			list.numFormats = 1;
		}
	}
	list.common.msgType = CB_FORMAT_LIST;
	list.formats = formats;
	(void)channel->ClientFormatList(channel, &list);
}


// #pragma mark - channel callbacks


RdpClipboard*
RdpClipboard::_This(CliprdrClientContext* channel)
{
	return (RdpClipboard*)channel->custom;
}


UINT
RdpClipboard::_Capabilities(CliprdrClientContext* channel,
	const CLIPRDR_CAPABILITIES* capabilities)
{
	RdpClipboard* self = _This(channel);
	if (self == NULL)
		return CHANNEL_RC_OK;
	const uint8_t* next = (const uint8_t*)capabilities->capabilitySets;
	for (uint32_t i = 0; i < capabilities->cCapabilitiesSets; i++) {
		const CLIPRDR_CAPABILITY_SET* set = (const CLIPRDR_CAPABILITY_SET*)next;
		if (set->capabilitySetType == CB_CAPSTYPE_GENERAL) {
			std::lock_guard<std::mutex> lock(self->fLock);
			self->fServerFlags
				= ((const CLIPRDR_GENERAL_CAPABILITY_SET*)set)->generalFlags;
		}
		next += set->capabilitySetLength;
	}
	return CHANNEL_RC_OK;
}


UINT
RdpClipboard::_MonitorReady(CliprdrClientContext* channel,
	const CLIPRDR_MONITOR_READY*)
{
	RdpClipboard* self = _This(channel);
	if (self == NULL)
		return CHANNEL_RC_OK;

	CLIPRDR_GENERAL_CAPABILITY_SET general = {};
	general.capabilitySetType = CB_CAPSTYPE_GENERAL;
	general.capabilitySetLength = CB_CAPSTYPE_GENERAL_LEN;
	general.version = CB_CAPS_VERSION_2;
	general.generalFlags = CB_USE_LONG_FORMAT_NAMES;
	if (self->fShareFiles) {
		general.generalFlags |= CB_STREAM_FILECLIP_ENABLED
			| CB_FILECLIP_NO_FILE_PATHS | CB_HUGE_FILE_SUPPORT_ENABLED;
	}
	CLIPRDR_CAPABILITIES capabilities = {};
	capabilities.common.msgType = CB_CLIP_CAPS;
	capabilities.cCapabilitiesSets = 1;
	capabilities.capabilitySets = (CLIPRDR_CAPABILITY_SET*)&general;
	UINT status = channel->ClientCapabilities(channel, &capabilities);
	if (status != CHANNEL_RC_OK)
		return status;
	{
		std::lock_guard<std::mutex> lock(self->fLock);
		self->fReady = true;
	}
	// The server waits for a format list, even an empty one.
	self->_Announce();
	return CHANNEL_RC_OK;
}


UINT
RdpClipboard::_FormatList(CliprdrClientContext* channel,
	const CLIPRDR_FORMAT_LIST* list)
{
	RdpClipboard* self = _This(channel);
	CLIPRDR_FORMAT_LIST_RESPONSE response = {};
	response.common.msgType = CB_FORMAT_LIST_RESPONSE;
	response.common.msgFlags = CB_RESPONSE_OK;
	UINT status = channel->ClientFormatListResponse(channel, &response);
	if (self == NULL || status != CHANNEL_RC_OK)
		return status;

	uint32_t files = 0;
	bool text = false;
	for (uint32_t i = 0; i < list->numFormats; i++) {
		const CLIPRDR_FORMAT& format = list->formats[i];
		if (format.formatName != NULL
			&& strcmp(format.formatName, kFileListName) == 0)
			files = format.formatId;
		else if (format.formatId == CF_UNICODETEXT)
			text = true;
	}

	uint32_t generation;
	uint32_t wanted = 0;
	{
		std::lock_guard<std::mutex> lock(self->fLock);
		generation = ++self->fGeneration;
		self->fFileFormat = files;
		// The remote clipboard is the current one now.
		self->fOffersText = false;
		self->fText.clear();
		self->fFiles.reset();
		if (files != 0 && self->fShareFiles)
			wanted = files;
		else if (text && self->fShareText)
			wanted = CF_UNICODETEXT;
	}
	if (wanted != 0) {
		self->fSession._Post([=] {
			self->_RequestData(wanted, generation, 0);
		});
	}
	return CHANNEL_RC_OK;
}


UINT
RdpClipboard::_FormatListResponse(CliprdrClientContext*,
	const CLIPRDR_FORMAT_LIST_RESPONSE*)
{
	return CHANNEL_RC_OK;
}


UINT
RdpClipboard::_DataRequest(CliprdrClientContext* channel,
	const CLIPRDR_FORMAT_DATA_REQUEST* request)
{
	RdpClipboard* self = _This(channel);
	std::vector<uint8_t> data;
	bool ok = false;
	std::shared_ptr<const std::vector<LocalFile>> files;
	uint32_t flags = 0;
	if (self != NULL) {
		std::lock_guard<std::mutex> lock(self->fLock);
		flags = self->fServerFlags;
		if (request->requestedFormatId == CF_UNICODETEXT && self->fOffersText) {
			data = TextToWindows(self->fText);
			ok = true;
		} else if (request->requestedFormatId == kOurFileFormat)
			files = self->fFiles;
	}
	if (files != NULL) {
		std::vector<FILEDESCRIPTORW> list(files->size());
		for (size_t i = 0; i < list.size(); i++) {
			const LocalFile& file = (*files)[i];
			FILEDESCRIPTORW& entry = list[i];
			memset(&entry, 0, sizeof(entry));
			entry.dwFlags = FD_ATTRIBUTES | FD_WRITESTIME | FD_FILESIZE
				| FD_PROGRESSUI;
			entry.dwFileAttributes = file.folder
				? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
			uint64_t time = ToFileTime(file.modified);
			entry.ftLastWriteTime.dwLowDateTime = (DWORD)time;
			entry.ftLastWriteTime.dwHighDateTime = (DWORD)(time >> 32);
			entry.nFileSizeLow = (DWORD)file.size;
			entry.nFileSizeHigh = (DWORD)(file.size >> 32);
			std::vector<uint16_t> name = Utf8ToUtf16(file.name);
			size_t length = std::min(name.size(), kMaxRemoteName);
			for (size_t j = 0; j < length; j++)
				entry.cFileName[j] = name[j];
		}
		BYTE* bytes = NULL;
		UINT32 size = 0;
		if (cliprdr_serialize_file_list_ex(flags, list.data(), list.size(),
				&bytes, &size) == NO_ERROR) {
			data.assign(bytes, bytes + size);
			ok = true;
		}
		free(bytes);
	}

	CLIPRDR_FORMAT_DATA_RESPONSE response = {};
	response.common.msgType = CB_FORMAT_DATA_RESPONSE;
	response.common.msgFlags = ok ? CB_RESPONSE_OK : CB_RESPONSE_FAIL;
	response.common.dataLen = data.size();
	response.requestedFormatData = data.data();
	return channel->ClientFormatDataResponse(channel, &response);
}


UINT
RdpClipboard::_DataResponse(CliprdrClientContext* channel,
	const CLIPRDR_FORMAT_DATA_RESPONSE* response)
{
	RdpClipboard* self = _This(channel);
	if (self == NULL)
		return CHANNEL_RC_OK;

	uint32_t format, generation;
	int attempt;
	{
		std::lock_guard<std::mutex> lock(self->fLock);
		format = self->fRequested;
		generation = self->fRequestGeneration;
		attempt = self->fRequestAttempt;
		self->fRequested = 0;
	}
	if (format == 0)
		return CHANNEL_RC_OK;

	bool ok = (response->common.msgFlags & CB_RESPONSE_OK) != 0;
	std::vector<uint8_t> data;
	if (ok && response->requestedFormatData != NULL) {
		data.assign(response->requestedFormatData,
			response->requestedFormatData + response->common.dataLen);
	}
	self->fSession._Post([=] {
		{
			std::lock_guard<std::mutex> lock(self->fLock);
			if (generation != self->fGeneration)
				return;
		}
		if (!ok) {
			if (attempt < (int)(sizeof(kRetryDelays) / sizeof(int))) {
				self->fSession._Post([=] {
					self->_RequestData(format, generation, attempt + 1);
				}, kRetryDelays[attempt]);
			}
		} else if (format == CF_UNICODETEXT) {
			self->fSession.fListener.SessionText(TextFromWindows(data.data(),
				data.size()));
		} else
			self->_GotFileList(data);
	});
	return CHANNEL_RC_OK;
}


UINT
RdpClipboard::_ContentsRequest(CliprdrClientContext* channel,
	const CLIPRDR_FILE_CONTENTS_REQUEST* request)
{
	RdpClipboard* self = _This(channel);
	std::shared_ptr<const std::vector<LocalFile>> files;
	if (self != NULL) {
		std::lock_guard<std::mutex> lock(self->fLock);
		files = self->fFiles;
	}

	std::vector<uint8_t> data;
	bool ok = false;
	if (files != NULL && request->listIndex < files->size()
		&& !(*files)[request->listIndex].folder) {
		const LocalFile& file = (*files)[request->listIndex];
		if ((request->dwFlags & FILECONTENTS_SIZE) != 0) {
			for (int i = 0; i < 8; i++)
				data.push_back(file.size >> (8 * i));
			ok = true;
		} else if ((request->dwFlags & FILECONTENTS_RANGE) != 0) {
			uint64_t position = (uint64_t)request->nPositionHigh << 32
				| request->nPositionLow;
			FILE* in = fopen(file.path.c_str(), "rb");
			if (in != NULL && fseeko(in, position, SEEK_SET) == 0) {
				data.resize(std::min(request->cbRequested, kMaxServed));
				data.resize(fread(data.data(), 1, data.size(), in));
				ok = ferror(in) == 0;
			}
			if (in != NULL)
				fclose(in);
		}
	}
	if (!ok)
		data.clear();

	CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
	response.common.msgType = CB_FILECONTENTS_RESPONSE;
	response.common.msgFlags = ok ? CB_RESPONSE_OK : CB_RESPONSE_FAIL;
	response.streamId = request->streamId;
	response.cbRequested = data.size();
	response.requestedData = data.data();
	return channel->ClientFileContentsResponse(channel, &response);
}


UINT
RdpClipboard::_ContentsResponse(CliprdrClientContext* channel,
	const CLIPRDR_FILE_CONTENTS_RESPONSE* response)
{
	RdpClipboard* self = _This(channel);
	if (self == NULL)
		return CHANNEL_RC_OK;
	bool ok = (response->common.msgFlags & CB_RESPONSE_OK) != 0;
	std::vector<uint8_t> data;
	if (response->cbRequested > kPartSize)
		ok = false;		// never asked for
	if (ok && response->requestedData != NULL) {
		data.assign(response->requestedData,
			response->requestedData + response->cbRequested);
	}
	uint32_t stream = response->streamId;
	self->fSession._Post([=] { self->_GotPart(stream, ok, data); });
	return CHANNEL_RC_OK;
}


// #pragma mark - the remote side's clipboard, in the session's thread


void
RdpClipboard::_RequestData(uint32_t format, uint32_t generation, int attempt)
{
	CliprdrClientContext* channel;
	{
		std::lock_guard<std::mutex> lock(fLock);
		if (!fReady || generation != fGeneration)
			return;
		if (fRequested != 0 && Now() - fRequestTime < kDataTimeout) {
			// Responses have no ID, so there can be only one request at a time.
			fSession._Post([=, this] {
				_RequestData(format, generation, attempt);
			}, 50);
			return;
		}
		fRequested = format;
		fRequestGeneration = generation;
		fRequestAttempt = attempt;
		fRequestTime = Now();
		channel = fChannel;
	}
	CLIPRDR_FORMAT_DATA_REQUEST request = {};
	request.common.msgType = CB_FORMAT_DATA_REQUEST;
	request.requestedFormatId = format;
	channel->lastRequestedFormatId = format;
	(void)channel->ClientFormatDataRequest(channel, &request);
}


void
RdpClipboard::_GotFileList(const std::vector<uint8_t>& data)
{
	FILEDESCRIPTORW* list = NULL;
	UINT32 count = 0;
	if (cliprdr_parse_file_list(data.data(), data.size(), &list, &count)
			!= NO_ERROR || count == 0 || count > kMaxFiles) {
		free(list);
		return;
	}

	if (fDownload != NULL)
		_EndDownload("Other files were copied on the remote computer.");

	FileOffer offer;
	offer.id = ++fOffer;
	std::set<std::string> folders;
	offer.sizeKnown = true;
	fRemoteFiles.clear();
	for (UINT32 i = 0; i < count; i++) {
		const FILEDESCRIPTORW& entry = list[i];
		uint16_t name[260];
		size_t length = 0;
		while (length < 260 && entry.cFileName[length] != 0) {
			name[length] = entry.cFileName[length];
			length++;
		}
		RemoteFile file;
		// An unusable name stays in the list as an empty one: the server knows the
		// files by their position.
		file.name = SafeRelativePath(Utf16ToUtf8(name, length));
		file.folder = (entry.dwFlags & FD_ATTRIBUTES) != 0
			&& (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		file.hasSize = (entry.dwFlags & FD_FILESIZE) != 0;
		file.size = file.hasSize && !file.folder
			? (uint64_t)entry.nFileSizeHigh << 32 | entry.nFileSizeLow : 0;
		file.modified = (entry.dwFlags & FD_WRITESTIME) != 0
			? FromFileTime((uint64_t)entry.ftLastWriteTime.dwHighDateTime << 32
				| entry.ftLastWriteTime.dwLowDateTime) : 0;
		// A name can need many folders that the list does not have.
		if (!AddParentFolders(file.name, folders)
			|| offer.files + folders.size() > kMaxFiles) {
			free(list);
			fRemoteFiles.clear();
			fSession.fListener.SessionClipboardError(
				"Too many files were copied on the remote computer.");
			return;
		}
		if (!file.name.empty() && file.folder)
			folders.insert(file.name);
		if (!file.name.empty() && !file.folder) {
			offer.files++;
			offer.sizeKnown = offer.sizeKnown && file.hasSize;
			offer.bytes = file.size > UINT64_MAX - offer.bytes
				? UINT64_MAX : offer.bytes + file.size;
		}
		fRemoteFiles.push_back(file);
	}
	free(list);
	offer.items = offer.files + folders.size();
	fSession.fListener.SessionFilesOffered(offer);
}


void
RdpClipboard::FetchFiles(uint32_t offer, const std::string& folder)
{
	if (fDownload != NULL)
		_EndDownload("Another copy was started.");
	// What the user agreed to may have been replaced since.
	if (fRemoteFiles.empty() || offer != fOffer) {
		fSession.fListener.SessionFilesDone({},
			"The remote computer's clipboard has changed.");
		return;
	}
	fDownload.reset(new Download);
	fDownload->folder = folder;
	for (const RemoteFile& file : fRemoteFiles) {
		if (!file.name.empty()) {
			fDownload->total = file.size > UINT64_MAX - fDownload->total
				? UINT64_MAX : fDownload->total + file.size;
		}
	}
	if (_CheckSpace())
		_NextPart();
}


void
RdpClipboard::MessageDropped()
{
	{
		std::lock_guard<std::mutex> lock(fLock);
		if (fRequested == 0)
			return;
		fRequested = 0;
	}
	fSession.fListener.SessionClipboardError(
		"What was copied on the remote computer is too large to paste here.");
}


// Ends the download if the rest of it does not fit.
bool
RdpClipboard::_CheckSpace()
{
	struct statvfs volume;
	if (statvfs(fDownload->folder.c_str(), &volume) != 0
		|| (fDownload->total - fDownload->done) / volume.f_frsize
			< (uint64_t)volume.f_bavail)
		return true;
	_EndDownload("There is not enough free space.");
	return false;
}


void
RdpClipboard::CancelFiles()
{
	if (fDownload != NULL)
		_EndDownload("Canceled.");
}


// Finishes files until there is something to ask the server for.
void
RdpClipboard::_NextPart()
{
	CliprdrClientContext* channel;
	{
		std::lock_guard<std::mutex> lock(fLock);
		channel = fReady ? fChannel : NULL;
	}
	if (channel == NULL) {
		_EndDownload("The connection ended.");
		return;
	}

	Download& d = *fDownload;
	while (d.index < fRemoteFiles.size()) {
		RemoteFile& file = fRemoteFiles[d.index];
		std::string path = d.folder + "/" + file.name;
		if (file.name.empty()) {
			d.index++;
			continue;
		}
		if (d.file == NULL) {
			// Make the parent folders; Windows lists them, others may not.
			size_t from = d.folder.size() + 1;
			size_t slash;
			while ((slash = path.find('/', from)) != std::string::npos) {
				mkdir(path.substr(0, slash).c_str(), 0755);
				from = slash + 1;
			}
			std::string top = d.folder + "/"
				+ file.name.substr(0, file.name.find('/'));
			if (std::find(d.created.begin(), d.created.end(), top)
					== d.created.end())
				d.created.push_back(top);
			if (file.folder) {
				if (mkdir(path.c_str(), 0755) != 0 && errno != EEXIST) {
					_EndDownload(std::string("A folder cannot be created: ")
						+ strerror(errno) + ".");
					return;
				}
				d.index++;
				continue;
			}
			d.file = fopen(path.c_str(), "wbx");
			if (d.file == NULL) {
				_EndDownload("“" + file.name + "” cannot be created: "
					+ strerror(errno) + ".");
				return;
			}
			d.position = 0;
		}
		if (file.hasSize && d.position >= file.size) {
			bool failed = fclose(d.file) != 0;
			d.file = NULL;
			if (failed) {
				_EndDownload(std::string("The files cannot be saved: ")
					+ strerror(errno) + ".");
				return;
			}
			if (file.modified > 0) {
				struct utimbuf times = { (time_t)file.modified,
					(time_t)file.modified };
				utime(path.c_str(), &times);
			}
			d.index++;
			continue;
		}

		CLIPRDR_FILE_CONTENTS_REQUEST request = {};
		request.common.msgType = CB_FILECONTENTS_REQUEST;
		request.streamId = d.stream = fNextStream++;
		request.listIndex = d.index;
		if (file.hasSize) {
			request.dwFlags = FILECONTENTS_RANGE;
			request.nPositionLow = (UINT32)d.position;
			request.nPositionHigh = (UINT32)(d.position >> 32);
			request.cbRequested = std::min<uint64_t>(kPartSize,
				file.size - d.position);
		} else {
			request.dwFlags = FILECONTENTS_SIZE;
			request.cbRequested = 8;
		}
		d.requested = file.hasSize ? request.cbRequested : 0;
		uint64_t id = d.request = fNextRequest++;
		if (channel->ClientFileContentsRequest(channel, &request)
				!= CHANNEL_RC_OK) {
			_EndDownload("The remote computer did not take the request.");
			return;
		}
		fSession._Post([=, this] {
			if (fDownload != NULL && fDownload->request == id)
				_EndDownload("The remote computer does not answer.");
		}, kPartTimeout);
		return;
	}
	_EndDownload("");
}


void
RdpClipboard::_GotPart(uint32_t stream, bool ok,
	const std::vector<uint8_t>& data)
{
	if (fDownload == NULL || stream != fDownload->stream)
		return;
	Download& d = *fDownload;
	RemoteFile& file = fRemoteFiles[d.index];
	d.stream = 0;
	d.request = 0;
	if (!ok) {
		_EndDownload("The remote computer did not send “" + file.name
			+ "”. It may have copied something else in the meantime.");
		return;
	}

	if (d.requested == 0) {
		if (data.size() < 8) {
			_EndDownload("The remote computer sent an invalid answer.");
			return;
		}
		file.size = 0;
		for (int i = 0; i < 8; i++)
			file.size |= (uint64_t)data[i] << (8 * i);
		file.hasSize = true;
		d.total = file.size > UINT64_MAX - d.total
			? UINT64_MAX : d.total + file.size;
		if (!_CheckSpace())
			return;
	} else {
		if (data.empty() || data.size() > d.requested) {
			_EndDownload("“" + file.name
				+ "” changed while it was being copied.");
			return;
		}
		if (fwrite(data.data(), 1, data.size(), d.file) != data.size()) {
			_EndDownload(std::string("The files cannot be saved: ")
				+ strerror(errno) + ".");
			return;
		}
		d.position += data.size();
		d.done += data.size();
		if (Now() - fLastProgress >= 200) {
			fLastProgress = Now();
			fSession.fListener.SessionFilesProgress(d.done, d.total);
		}
	}
	_NextPart();
}


void
RdpClipboard::_CloseFile()
{
	if (fDownload->file != NULL)
		fclose(fDownload->file);
	fDownload->file = NULL;
}


void
RdpClipboard::_EndDownload(const std::string& error)
{
	_CloseFile();
	std::unique_ptr<Download> download = std::move(fDownload);
	fSession.fListener.SessionFilesDone(download->created, error);
}
