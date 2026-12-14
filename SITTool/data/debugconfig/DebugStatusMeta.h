#pragma once

/*
	DebugStatusMeta —— DebugStatus 的 Qt 元类型声明

	为什么单开一个头：
	`DebugStatus.h` 要保持"纯 C++、可 g++ 独立单测"（与 DcVarMapper / MiniXml 一致），
	不能把 <QMetaType> 引进去。而跨线程信号（worker 线程 → UI 线程，QueuedConnection）
	要求按值传的结构体先被 Q_DECLARE_METATYPE，故声明放这里。

	注册点：main.cpp 的 registerMyType() —— `qRegisterMetaType<DebugStatus>("DebugStatus")`。
	少了注册，QueuedConnection 会在运行期丢连接并打印
	"QObject::connect: Cannot queue arguments of type 'DebugStatus'"。
*/

#include <QMetaType>

#include "DebugStatus.h"

Q_DECLARE_METATYPE(DebugStatus)
