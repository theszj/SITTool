#include "APITools.h"

const QList<QString> getUMSPMAICDFullNameList(const QString &searchDir, bool recurve /*= true*/)
{
	QList<QString> result;

	QDir dir(searchDir);
	QList<QFileInfo> list = dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
	for (int i = 0; i < list.size(); ++i)
	{
		const QFileInfo &fileInfo = list[i];
		if (recurve && fileInfo.isDir())
		{
			result.append(getUMSPMAICDFullNameList(fileInfo.filePath(), recurve));
		}
		else
		{
			QString fullName = fileInfo.filePath();
			if (fullName.endsWith("Convert.xlsx", Qt::CaseInsensitive))
			{
				result.append(fullName);
			}
		}
	}

	return result;
}

unsigned char calcFrameChecksum(const QByteArray &data, int dataLength /*= 31*/)
{
	if (data.size() < dataLength)
	{
		dataLength = data.size();
	}
	unsigned char result = 0;
	for (int i = 0; i < dataLength; ++i)
	{
		result += data[i];
	}
	return result;
}

unsigned short calc16FrameChecksum(unsigned char *buf, int Len)
{
	int ii = 0;
	unsigned char cCur = 0, cTemp = 0;
	unsigned short wResult = 0;
	if ((Len <= 0) || (Len > 65535) || (NULL == buf)) {
		return  0xffff;
	}
	for (ii = 0; ii < Len - 2; ii++)
	{
		cCur = buf[ii];
		cTemp = wResult & 0xff;
		cCur ^= cTemp;
		cTemp = wResult >> 8;
		wResult = CrcTable[cCur];
		wResult ^= cTemp;
	}
	return wResult;
}

const QString getRegisterNumber(QString serialNumber)
{
	QString temp = "";
	for (int i = 0; i < 8; i++)
	{
		temp += serialNumber.mid(5 * i, 4);
	}

	//字符串 MD5算法加密
	QByteArray btArray;
	btArray.append(temp);

	QCryptographicHash hash1(QCryptographicHash::Md5);//Md5加密算法
	hash1.addData(btArray); //添加数据

	QByteArray resultArray = hash1.result(); //返回最终的散列值

	QCryptographicHash hash2(QCryptographicHash::Md5);//Md5加密算法
	hash2.addData(resultArray); //添加数据

	resultArray = hash2.result(); //返回最终的散列值

	QString md5 = resultArray.toHex().toUpper();//转换为16进制字符串

	QString retemp = "";
	for (int i = 0; i < 7; i++)
	{
		retemp += md5.mid(4 * i, 4) + "-";
	}
	retemp += md5.mid(28, 4);

	return retemp;
}
