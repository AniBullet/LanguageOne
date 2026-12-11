/*
 * @Description: 
 * @Author: Bullet.S
 * @Date: 2025-12-12 20:45:47
 * @LastEditors: Bullet.S
 * @LastEditTime: 2025-12-17 11:33:11
 * @Email: animator.bullet@foxmail.com
 */
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Runtime/Launch/Resources/Version.h"

/**
 * 版本兼容性处理 - Version Compatibility Layer
 * 
 * 最低支持 UE 5.1 及以上版本。
 * Minimum requirement: UE 5.1 or later.
 */

// ========== URL 编码兼容 ==========
#include "GenericPlatform/GenericPlatformHttp.h"
#define LANGUAGEONE_URL_ENCODE(Text) FGenericPlatformHttp::UrlEncode(Text)

// ========== Slate 样式兼容 ==========
// UE 5.1+ 统一使用 FAppStyle
#include "Styling/AppStyle.h"

// ========== StringTable API 兼容 ==========
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Internationalization/Text.h"

// 前向声明
class ULanguageOneSettings;

// StringTable 辅助函数
namespace LanguageOneStringTableHelper
{
	// 枚举 StringTable 的所有键
	inline void EnumerateStringTableKeys(const FStringTableConstRef& StringTableData, TArray<FString>& OutKeys)
	{
		StringTableData->EnumerateKeysAndSourceStrings([&OutKeys](const FTextKey& InKey, const FString& InSourceString) -> bool
		{
			// GetChars() 自 5.5 起弃用，5.5+ 改用 ToString()
#if (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5)
			OutKeys.Add(InKey.ToString());
#else
			OutKeys.Add(FString(InKey.GetChars()));
#endif
			return true; // 继续枚举
		});
	}
	
	// 查找 StringTable 条目
	inline FString FindStringTableEntry(const FStringTableConstRef& StringTableData, const FString& Key)
	{
		// UE 5.0+ 返回 FStringTableEntryConstPtr (TSharedPtr<const FStringTableEntry>)
		auto Entry = StringTableData->FindEntry(FTextKey(Key));
		if (Entry.IsValid())
		{
			return Entry->GetSourceString();
		}
		return FString();
	}
	
	// 设置 StringTable 条目
	inline void SetStringTableEntry(UStringTable* StringTable, const FString& Key, const FString& Value)
	{
		if (StringTable)
		{
			FStringTableRef MutableData = StringTable->GetMutableStringTable();
#if (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
			MutableData->SetSourceString(FTextKey(Key), Value, FString());
#else
			MutableData->SetSourceString(FTextKey(Key), Value);
#endif
		}
	}
	
	// 设置 StringTable 条目的元数据（用于存储原文，不显示在 UI 中）
	inline void SetStringTableEntryMetaData(UStringTable* StringTable, const FString& Key, const FName& MetaDataId, const FString& MetaDataValue)
	{
		if (StringTable)
		{
			FStringTableRef MutableData = StringTable->GetMutableStringTable();
			MutableData->SetMetaData(FTextKey(Key), MetaDataId, MetaDataValue);
		}
	}
	
	// 删除 StringTable 条目的一条元数据（设成空值会留下这个键）
	inline void RemoveStringTableEntryMetaData(UStringTable* StringTable, const FString& Key, const FName& MetaDataId)
	{
		if (StringTable)
		{
			StringTable->GetMutableStringTable()->RemoveMetaData(FTextKey(Key), MetaDataId);
		}
	}

	// 获取 StringTable 条目的元数据
	inline FString GetStringTableEntryMetaData(const FStringTableConstRef& StringTableData, const FString& Key, const FName& MetaDataId)
	{
		return StringTableData->GetMetaData(FTextKey(Key), MetaDataId);
	}
	
}

// ========== Blueprint MetaData 兼容 ==========
#include "Engine/Blueprint.h"

namespace LanguageOneBlueprintHelper
{
	// 查找变量元数据
	inline FString GetVariableMetaData(const FBPVariableDescription& Variable, const FName& Key)
	{
		if (Variable.HasMetaData(Key))
		{
			return Variable.GetMetaData(Key);
		}
		return FString();
	}

	// 设置变量元数据
	inline void SetVariableMetaData(FBPVariableDescription& Variable, const FName& Key, const FString& Value)
	{
		// const_cast 是为了适配 SetMetaData 非 const 签名
		FBPVariableDescription& MutableVariable = const_cast<FBPVariableDescription&>(Variable);
		MutableVariable.SetMetaData(Key, Value);
	}

	// 获取变量 Tooltip（安全版本，避免崩溃）
	inline FString GetVariableTooltip(const FBPVariableDescription& Variable)
	{
		try
		{
			if (Variable.VarName.IsNone())
			{
				return FString();
			}
			return GetVariableMetaData(Variable, FBlueprintMetadata::MD_Tooltip);
		}
		catch (...)
		{
			return FString();
		}
	}
	
	// 设置变量 Tooltip（安全版本）
	inline void SetVariableTooltip(FBPVariableDescription& Variable, const FString& Tooltip)
	{
		try
		{
			if (!Variable.VarName.IsNone())
			{
				SetVariableMetaData(Variable, FBlueprintMetadata::MD_Tooltip, Tooltip);
			}
		}
		catch (...)
		{
		}
	}
}

// ========== AssetData 兼容 ==========
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"

namespace LanguageOneAssetDataHelper
{
	// 获取资产类名
	inline FString GetAssetClassName(const FAssetData& AssetData)
	{
		// UE 5.1+ 统一使用 AssetClassPath
		return AssetData.AssetClassPath.ToString();
	}


	// 根据 ObjectPath 获取 AssetData
	inline FAssetData GetAssetByObjectPath(IAssetRegistry& AssetRegistry, const FSoftObjectPath& ObjectPath)
	{
		// UE 5.1+ 直接支持 FSoftObjectPath
		return AssetRegistry.GetAssetByObjectPath(ObjectPath);
	}
}

// ========== UMG 兼容 ==========
#include "Components/EditableText.h"
#include "Components/EditableTextBox.h"

namespace LanguageOneUMGHelper
{
	inline FText GetEditableTextHintText(UEditableText* EditableText)
	{
		return EditableText->GetHintText();
	}

	inline FText GetEditableTextBoxHintText(UEditableTextBox* EditableTextBox)
	{
		return EditableTextBox->GetHintText();
	}
}

// ========== Blueprint Function Metadata 兼容 ==========
namespace LanguageOneBlueprintMetadataHelper
{
	inline bool HasMetaData(const FKismetUserDeclaredFunctionMetadata& Metadata, const FName& Key)
	{
		return Metadata.HasMetaData(Key);
	}

	inline void SetMetaData(FKismetUserDeclaredFunctionMetadata& Metadata, const FName& Key, const FString& Value)
	{
		Metadata.SetMetaData(Key, Value);
	}
}


// ========== Config 兼容 ==========
#include "Misc/ConfigCacheIni.h"

namespace LanguageOneConfigHelper
{
	// 从已加载的配置底层（Base / Default 等）里去掉一个段，保存时这个段的值就不再被当成"和底层相同"而略过。
	// 5.5 起底层合并在 FConfigBranch::FinalCombinedLayers，之前在 FConfigFile::SourceConfigFile。
	inline void RemoveSectionFromLoadedLayers(const FString& Section, const FString& IniFilename)
	{
		FConfigFile* File = GConfig ? GConfig->FindConfigFile(IniFilename) : nullptr;
		if (!File)
		{
			return;
		}
#if (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5))
		if (File->Branch)
		{
			File->Branch->FinalCombinedLayers.Remove(Section);
		}
#else
		if (File->SourceConfigFile)
		{
			File->SourceConfigFile->Remove(Section);
		}
#endif
	}

	inline void MarkDirty(const FString& IniFilename)
	{
		if (FConfigFile* File = GConfig ? GConfig->FindConfigFile(IniFilename) : nullptr)
		{
			File->Dirty = true;
		}
	}
}
