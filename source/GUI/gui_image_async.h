#ifndef _GUIIMAGEASYNC_H_
#define _GUIIMAGEASYNC_H_

#include <vector>
#include "gui.h"

typedef GuiImageData * (*ImageLoaderCallback)(void *arg);

class GuiImageAsync: public GuiImage
{
	public:
		GuiImageAsync(const char *Filename, GuiImageData * PreloadImg);
		GuiImageAsync(ImageLoaderCallback Callback, const void *Arg, int ArgLen, GuiImageData * PreloadImg);
		virtual ~GuiImageAsync();

		static void ClearQueue();
		//! Drop the queue, wait for any in-flight decode to finish, and park the
		//! thread. Used before operations that reclaim/overwrite MEM2 (e.g. copying
		//! an emulator/homebrew DOL into the heap region) so the loader is not
		//! allocating there concurrently. The thread self-resumes on the next
		//! ThreadAddImage, so no explicit resume is needed.
		static void HaltThread();
	private:
		GuiImageData *imgData;
		ImageLoaderCallback callback;
		void *arg;

		static void * GuiImageAsyncThread(void *arg);
		static void ThreadAddImage(GuiImageAsync* Image);
		static void ThreadRemoveImage(GuiImageAsync* Image);
		static u32 ThreadInit();
		static u32 ThreadExit();

		static std::vector<GuiImageAsync *> List;
		static lwp_t Thread;
		static mutex_t ListLock;
		static GuiImageAsync * InUse;
		static u32 ThreadCount;
		static bool ThreadSleep;
		static bool CloseThread;
};

#endif /*_GUIIMAGEASYNC_H_*/
