/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef RDP_CLIPBOARD_H
#define RDP_CLIPBOARD_H

#include <stdio.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <freerdp/client/cliprdr.h>

#include "RdpSession.h"
#include "Transfer.h"

// The clipboard channel ([MS-RDPECLIP]). Text that was copied on the remote computer is
// fetched at once, because the clipboard here cannot ask for it later. Files are only
// announced, because they can be large.
//
// The channel's callbacks run in a thread of FreeRDP. Everything else runs in the
// session's thread. fLock is never held while calling out.
class RdpClipboard {
public:
							RdpClipboard(RdpSession& session, bool text,
								bool files);
							~RdpClipboard();

			void			Attach(CliprdrClientContext* channel);
			void			Detach();

			void			OfferText(const std::string& text);
			void			OfferFiles(const std::vector<std::string>& paths);
			void			OfferNothing();
			void			FetchFiles(uint32_t offer, const std::string& folder);
			// The server sent a message that is too long.
			void			MessageDropped();
			void			CancelFiles();

private:
			struct RemoteFile {
				std::string	name;		// relative path here
				bool		folder;
				bool		hasSize;
				uint64_t	size;
				int64_t		modified;
			};

			struct Download {
				std::string	folder;
				size_t		index = 0;
				uint64_t	position = 0;
				uint64_t	done = 0;
				uint64_t	total = 0;
				uint32_t	stream = 0;
				uint32_t	requested = 0;	// 0: asked for the size
				uint64_t	request = 0;	// for the timeout
				FILE*		file = NULL;
				std::vector<std::string> created;
			};

	static	RdpClipboard*	_This(CliprdrClientContext* channel);
	static	UINT			_MonitorReady(CliprdrClientContext* channel,
								const CLIPRDR_MONITOR_READY*);
	static	UINT			_Capabilities(CliprdrClientContext* channel,
								const CLIPRDR_CAPABILITIES* capabilities);
	static	UINT			_FormatList(CliprdrClientContext* channel,
								const CLIPRDR_FORMAT_LIST* list);
	static	UINT			_FormatListResponse(CliprdrClientContext* channel,
								const CLIPRDR_FORMAT_LIST_RESPONSE*);
	static	UINT			_DataRequest(CliprdrClientContext* channel,
								const CLIPRDR_FORMAT_DATA_REQUEST* request);
	static	UINT			_DataResponse(CliprdrClientContext* channel,
								const CLIPRDR_FORMAT_DATA_RESPONSE* response);
	static	UINT			_ContentsRequest(CliprdrClientContext* channel,
								const CLIPRDR_FILE_CONTENTS_REQUEST* request);
	static	UINT			_ContentsResponse(CliprdrClientContext* channel,
								const CLIPRDR_FILE_CONTENTS_RESPONSE* response);

			void			_Announce();
			void			_RequestData(uint32_t format, uint32_t generation,
								int attempt);
			void			_GotFileList(const std::vector<uint8_t>& data);
			void			_NextPart();
			void			_GotPart(uint32_t stream, bool ok,
								const std::vector<uint8_t>& data);
			void			_CloseFile();
			bool			_CheckSpace();
			void			_EndDownload(const std::string& error);

			RdpSession&		fSession;
			const bool		fShareText;
			const bool		fShareFiles;

			std::mutex		fLock;
			CliprdrClientContext* fChannel;
			bool			fReady;
			uint32_t		fServerFlags;

			// What this side offers
			bool			fOffersText;
			std::string		fText;
			std::shared_ptr<const std::vector<LocalFile>> fFiles;

			// What the remote side offers
			uint32_t		fGeneration;	// counts its copies
			uint32_t		fRequested;		// the format asked for, 0 if none
			uint32_t		fRequestGeneration;
			int				fRequestAttempt;
			int64_t			fRequestTime;
			uint32_t		fFileFormat;

			// Only used in the session's thread
			std::vector<RemoteFile> fRemoteFiles;
			uint32_t		fOffer;			// the ID of these files
			std::unique_ptr<Download> fDownload;
			uint32_t		fNextStream;
			uint64_t		fNextRequest;
			int64_t			fLastProgress;
};

#endif
