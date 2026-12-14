#include "TsNvm.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#  include <direct.h>
#  define TS_MKDIR(p) _mkdir(p)
#else
#  define TS_MKDIR(p) mkdir((p), 0777)
#endif

namespace ts
{

namespace
{

/* 逐级建目录；已存在不算错。Windows 用 _mkdir（一次一级）。 */
bool ensureDir(const std::string &dir)
{
	if (dir.empty())
	{
		return true;
	}

	std::string cur;
	for (size_t i = 0; i < dir.size(); ++i)
	{
		const char c = dir[i];
		if (c == '/' || c == '\\')
		{
			/* "E:" 这类盘符本身不能 mkdir */
			const bool driveOnly = (cur.size() == 2 && cur[1] == ':');
			if (!cur.empty() && !driveOnly)
			{
				if (TS_MKDIR(cur.c_str()) != 0 && errno != EEXIST)
				{
					return false;
				}
			}
			cur.push_back('/');		/* 统一用 /，fopen 在 Windows 也认 */
		}
		else
		{
			cur.push_back(c);
		}
	}

	if (!cur.empty() && !(cur.size() == 2 && cur[1] == ':'))
	{
		if (TS_MKDIR(cur.c_str()) != 0 && errno != EEXIST)
		{
			return false;
		}
	}
	return true;
}

bool readWholeFile(const std::string &path, std::vector<uint8_t> &out)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (f == NULL)
	{
		return false;
	}

	out.clear();
	uint8_t buf[4096];
	size_t n = 0;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
	{
		out.insert(out.end(), buf, buf + n);
	}
	const bool ok = (ferror(f) == 0);
	fclose(f);
	return ok;
}

} /* namespace */

Nvm::Nvm()
	: m_activeSlot(0)
	, m_activeSeq(0)
	, m_activeCrc(0)
	, m_abortAfter(-1)
{
}

std::string Nvm::slotPath(char slot) const
{
	return m_dir + std::string("/nvm_") + (char)slot + ".bin";
}

std::string Nvm::activePath() const
{
	return m_dir + "/active.txt";
}

std::string Nvm::bootPath() const
{
	return m_dir + "/boot.seq";
}

char Nvm::otherSlot() const
{
	return (m_activeSlot == 'a') ? 'b' : 'a';
}

Result Nvm::open(const std::string &dir, std::string &err)
{
	m_dir = dir;
	m_activeSlot = 0;
	m_activeSeq = 0;
	m_activeCrc = 0;

	if (!ensureDir(m_dir))
	{
		err = "建目录失败：" + m_dir;
		return ErrIo;
	}

	parseActive();		/* 文件不存在 = 首次上电，不算失败 */
	return Ok;
}

void Nvm::parseActive()
{
	FILE *f = fopen(activePath().c_str(), "rb");
	if (f == NULL)
	{
		return;
	}

	char line[128];
	char slot = 0;
	uint32_t seq = 0;
	uint32_t crc = 0;
	bool hasSeq = false;
	bool hasCrc = false;

	while (fgets(line, (int)sizeof(line), f) != NULL)
	{
		char c = 0;
		unsigned v = 0;
		if (sscanf(line, "slot=%c", &c) == 1)
		{
			slot = c;
		}
		else if (sscanf(line, "seq=%u", &v) == 1)
		{
			seq = (uint32_t)v;
			hasSeq = true;
		}
		else if (sscanf(line, "crc=0x%x", &v) == 1 || sscanf(line, "crc=%u", &v) == 1)
		{
			crc = (uint32_t)v;
			hasCrc = true;
		}
	}
	fclose(f);

	if ((slot == 'a' || slot == 'b') && hasSeq && hasCrc)
	{
		m_activeSlot = slot;
		m_activeSeq = seq;
		m_activeCrc = (uint16_t)(crc & 0xFFFFu);
	}
}

bool Nvm::slotExists(char slot) const
{
	if (slot != 'a' && slot != 'b')
	{
		return false;
	}
	FILE *f = fopen(slotPath(slot).c_str(), "rb");
	if (f == NULL)
	{
		return false;
	}
	fclose(f);
	return true;
}

Result Nvm::readSlot(char slot, std::vector<uint8_t> &out, std::string &err) const
{
	if (slot != 'a' && slot != 'b')
	{
		err = "槽号非法";
		return ErrParam;
	}
	if (!readWholeFile(slotPath(slot), out))
	{
		err = "读槽失败：" + slotPath(slot);
		return ErrIo;
	}
	return Ok;
}

Result Nvm::writeSlot(char slot, const uint8_t *data, size_t len, std::string &err)
{	const std::string path = slotPath(slot);
	FILE *f = fopen(path.c_str(), "wb");
	if (f == NULL)
	{
		err = "打开槽文件失败：" + path;
		return ErrIo;
	}

	size_t toWrite = len;
	if (m_abortAfter >= 0 && (size_t)m_abortAfter < toWrite)
	{
		toWrite = (size_t)m_abortAfter;		/* 半写：只落这么多就"掉电" */
	}

	size_t written = 0;
	if (toWrite > 0)
	{
		written = fwrite(data, 1, toWrite, f);
	}
	fflush(f);
	fclose(f);

	if (written != toWrite || toWrite != len)
	{
		err = "槽写入不完整（" + std::string(1, slot) + "）";
		return ErrIo;
	}
	return Ok;
}

/* TS19b-3：核心用的原语。写不附加头、不回读、不动 active；
   是否成功由核心自己回读判定（nvm.c:221-226）。 */
Result Nvm::writeSlotRaw(char slot, const uint8_t *data, size_t len, std::string &err)
{
	if (slot != 'a' && slot != 'b')
	{
		err = "槽号非法";
		return ErrParam;
	}
	if (data == NULL || len == 0u)
	{
		err = "空配置";
		return ErrParam;
	}
	return writeSlot(slot, data, len, err);
}

Result Nvm::eraseSlot(char slot, std::string &err)
{
	if (slot != 'a' && slot != 'b')
	{
		err = "槽号非法";
		return ErrParam;
	}
	const std::string path = slotPath(slot);
	if (remove(path.c_str()) != 0 && errno != ENOENT)
	{
		err = "删槽失败：" + path;
		return ErrIo;
	}
	return Ok;
}

Result Nvm::writeActive(char slot, uint32_t seq, uint16_t crc, std::string &err)
{
	const std::string tmp = activePath() + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (f == NULL)
	{
		err = "写 active 临时文件失败：" + tmp;
		return ErrIo;
	}

	fprintf(f, "slot=%c\nseq=%u\ncrc=0x%04X\n", slot, seq, (unsigned)crc);
	const bool ok = (ferror(f) == 0);
	fflush(f);
	fclose(f);
	if (!ok)
	{
		err = "写 active 临时文件失败：" + tmp;
		return ErrIo;
	}

	remove(activePath().c_str());
	if (rename(tmp.c_str(), activePath().c_str()) != 0)
	{
		err = "提交 active 失败（改名）：" + activePath();
		return ErrIo;
	}
	return Ok;
}

Result Nvm::commit(const uint8_t *blob, size_t len, uint32_t seq, uint16_t crc,
				   std::string &err)
{
	if (blob == NULL || len == 0)
	{
		err = "空配置";
		return ErrParam;
	}

	const char slot = otherSlot();

	Result r = writeSlot(slot, blob, len, err);
	if (r != Ok)
	{
		return r;
	}

	/* 回读逐字节：写成功不等于写对（擦写、截断、缓存） */
	std::vector<uint8_t> back;
	r = readSlot(slot, back, err);
	if (r != Ok)
	{
		return r;
	}
	if (back.size() != len || memcmp(&back[0], blob, len) != 0)
	{
		err = "回读不一致（槽 " + std::string(1, slot) + "）";
		return ErrIo;
	}

	r = writeActive(slot, seq, crc, err);
	if (r != Ok)
	{
		return r;
	}

	m_activeSlot = slot;
	m_activeSeq = seq;
	m_activeCrc = crc;
	return Ok;
}

Result Nvm::loadBootSeq(uint32_t &seq, std::string &err) const
{
	seq = 0;
	FILE *f = fopen(bootPath().c_str(), "rb");
	if (f == NULL)
	{
		return Ok;			/* 首次上电：没有文件即 0 */
	}
	unsigned v = 0;
	const int n = fscanf(f, "%u", &v);
	fclose(f);
	if (n != 1)
	{
		err = "boot.seq 内容非法：" + bootPath();
		return ErrIo;
	}
	seq = (uint32_t)v;
	return Ok;
}

Result Nvm::bumpBootSeq(uint32_t &seq, std::string &err)
{
	uint32_t cur = 0;
	Result r = loadBootSeq(cur, err);
	if (r != Ok)
	{
		return r;
	}

	const uint32_t next = cur + 1u;
	const std::string tmp = bootPath() + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (f == NULL)
	{
		err = "写 boot.seq 失败：" + tmp;
		return ErrIo;
	}
	fprintf(f, "%u\n", (unsigned)next);
	const bool ok = (ferror(f) == 0);
	fflush(f);
	fclose(f);
	if (!ok)
	{
		err = "写 boot.seq 失败：" + tmp;
		return ErrIo;
	}
	remove(bootPath().c_str());
	if (rename(tmp.c_str(), bootPath().c_str()) != 0)
	{
		err = "提交 boot.seq 失败（改名）";
		return ErrIo;
	}

	seq = next;
	return Ok;
}

Result Nvm::clearAll(std::string &err)
{	const char slots[2] = { 'a', 'b' };
	for (int i = 0; i < 2; ++i)
	{
		if (remove(slotPath(slots[i]).c_str()) != 0 && errno != ENOENT)
		{
			err = "删槽失败：" + slotPath(slots[i]);
			return ErrIo;
		}
	}
	if (remove(activePath().c_str()) != 0 && errno != ENOENT)
	{
		err = "删 active 失败：" + activePath();
		return ErrIo;
	}
	remove((activePath() + ".tmp").c_str());

	m_activeSlot = 0;
	m_activeSeq = 0;
	m_activeCrc = 0;
	return Ok;
}

} /* namespace ts */
