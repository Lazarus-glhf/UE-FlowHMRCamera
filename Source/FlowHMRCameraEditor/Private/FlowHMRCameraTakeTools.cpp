#include "FlowHMRCameraTakeTools.h"
#include "FlowHMRCameraBakeLibrary.h"
#include "FlowHMRCameraBakeUtils.h"
#include "FlowHMRCameraNaming.h"
#include "FlowHMRCameraTake.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CoreGlobals.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IDetailsView.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/App.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SPrimaryButton.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FlowHMRCameraTakeTools)

DEFINE_LOG_CATEGORY_STATIC(LogFlowHMRCameraTakeTools, Log, All);

#define LOCTEXT_NAMESPACE "FlowHMRCameraTakeTools"

namespace FlowHMR::TakeTools
{
	/** 对话框里最多列出的行数，其余只计数。 */
	constexpr int32 MaxListedLines = 20;

	/** 一个 Take 的导出计划。 */
	struct FTakePlan
	{
		UFlowHMRCameraTake* Take = nullptr;
		TArray<FFlowHMRExportOutput> Outputs;
	};

	/** 是否有用户可以询问（条件与导入窗口一致）。 */
	bool CanPrompt()
	{
		return !IsRunningCommandlet() && !FApp::IsUnattended() && !GIsRunningUnattendedScript && FSlateApplication::IsInitialized();
	}

	/** 按模板展开资产名。Shot 为空时不能用镜头占位符。 */
	bool ExpandAssetName(const FString& Template, const UFlowHMRCameraTake& Take, const FFlowHMRCameraShot* Shot, FString& OutName, FString& OutError)
	{
		OutName.Reset();
		int32 Index = 0;
		while (Index < Template.Len())
		{
			const TCHAR Char = Template[Index];
			if (Char == TEXT('}'))
			{
				OutError = TEXT("多余的 '}'。");
				return false;
			}
			if (Char != TEXT('{'))
			{
				OutName.AppendChar(Char);
				++Index;
				continue;
			}

			const int32 Close = Template.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + 1);
			if (Close == INDEX_NONE)
			{
				OutError = TEXT("缺少 '}'。");
				return false;
			}
			const FString Token = Template.Mid(Index + 1, Close - Index - 1);
			Index = Close + 1;

			if (Token == TEXT("Name"))
			{
				OutName += FlowHMR::Naming::GetTakeBaseName(Take.GetName());
				continue;
			}
			if (Token == TEXT("Take"))
			{
				OutName += Take.GetName();
				continue;
			}

			const bool bShotToken = Token == TEXT("ShotId") || Token == TEXT("ShotStart") || Token == TEXT("DupSuffix");
			if (!bShotToken)
			{
				OutError = FString::Printf(TEXT("未知占位符 {%s}。"), *Token);
				return false;
			}
			if (!Shot)
			{
				OutError = FString::Printf(TEXT("{%s} 只能用于按镜头导出的资产。"), *Token);
				return false;
			}
			if (Token == TEXT("ShotId"))
			{
				OutName += FString::Printf(TEXT("%03d"), Shot->ShotId);
			}
			else if (Token == TEXT("ShotStart"))
			{
				OutName += FString::FromInt(Shot->StartFrame);
			}
			else
			{
				OutName += FlowHMR::Bake::DuplicateShotSuffix(Take, *Shot);
			}
		}

		if (OutName.IsEmpty())
		{
			OutError = TEXT("展开后为空。");
			return false;
		}
		return true;
	}

	/** 导出项写到 Folder/AssetName，并检查能否写入。 */
	FFlowHMRExportOutput MakeOutput(const FString& Folder, const FString& AssetName, const FFlowHMRExportItem& Item)
	{
		FFlowHMRExportOutput Output;
		Output.Item = Item;
		Output.PackagePath = Folder;
		Output.AssetName = AssetName;
		const FString PackageName = Output.GetPackageName();

		// 与 MoveToAssetPackage 的检查一致。
		FText Reason;
		if (!FName::IsValidXName(AssetName, INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS, &Reason)
			|| !FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots*/ false, &Reason))
		{
			Output.Status = EFlowHMRExportOutputStatus::Blocked;
			Output.BlockedReason = FString::Printf(TEXT("资产名不合法：%s"), *Reason.ToString());
			return Output;
		}
		if (FEditorFileUtils::IsMapPackageAsset(PackageName))
		{
			Output.Status = EFlowHMRExportOutputStatus::Blocked;
			Output.BlockedReason = TEXT("已有同名地图");
			return Output;
		}

		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByPackageName(FName(*PackageName), Assets);
		const FName ObjectName(*AssetName);
		for (const FAssetData& Asset : Assets)
		{
			if (Asset.AssetName != ObjectName || Asset.AssetClassPath != Item.AssetClass->GetClassPathName())
			{
				Output.Status = EFlowHMRExportOutputStatus::Blocked;
				Output.BlockedReason = FString::Printf(TEXT("已被 %s（%s）占用"), *Asset.AssetName.ToString(), *Asset.AssetClassPath.GetAssetName().ToString());
				return Output;
			}
		}
		Output.Status = Assets.IsEmpty() ? EFlowHMRExportOutputStatus::New : EFlowHMRExportOutputStatus::Replaces;
		return Output;
	}

	/** 列出导出项并展开资产名。资产名只在这里展开一次，导出时直接使用。 */
	bool BuildPlan(UFlowHMRCameraTake* Take, const UFlowHMRCameraTakeExporter* Exporter, TArray<FFlowHMRExportOutput>& OutOutputs, FString& OutError)
	{
		OutOutputs.Reset();
		OutError.Reset();
		if (!Exporter)
		{
			OutError = TEXT("没有导出器。");
			return false;
		}
		if (!Take)
		{
			OutError = TEXT("没有 Take。");
			return false;
		}
		if (Exporter->OutputFolder.Path.TrimStartAndEnd().IsEmpty() && !Take->IsAsset())
		{
			OutError = TEXT("Take 不是资产，没有所在目录，请指定输出目录。");
			return false;
		}

		const FString Folder = UFlowHMRCameraTakeTools::GetExportFolder(Take, Exporter->OutputFolder);
		FText Reason;
		if (!FPackageName::IsValidLongPackageName(Folder / TEXT("Asset"), /*bIncludeReadOnlyRoots*/ false, &Reason))
		{
			OutError = FString::Printf(TEXT("输出目录 '%s' 无效：%s"), *Folder, *Reason.ToString());
			return false;
		}

		// 导出器按处理后的镜头列出导出项，先刷新，保证镜头序号和占位符对得上。
		Take->RefreshProcessedShots();
		TArray<FFlowHMRExportItem> Items;
		if (!Exporter->GetExportItems(*Take, Items, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("导出器无法列出导出项。");
			}
			return false;
		}

		const TArray<FFlowHMRCameraShot>& Shots = Take->GetShots(EFlowHMRCameraData::Processed);
		TSet<FString> UsedNames;
		for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
		{
			const FFlowHMRExportItem& Item = Items[ItemIndex];
			if (!Item.AssetClass)
			{
				OutError = TEXT("导出项没有资产类型。");
				return false;
			}
			for (const int32 Dependency : Item.DependsOn)
			{
				if (Dependency < 0 || Dependency >= ItemIndex)
				{
					OutError = FString::Printf(TEXT("导出项 %d 的依赖项 %d 无效（必须排在它之前）。"), ItemIndex, Dependency);
					return false;
				}
			}

			const FFlowHMRCameraShot* Shot = nullptr;
			if (Item.ShotIndex != INDEX_NONE)
			{
				if (!Shots.IsValidIndex(Item.ShotIndex))
				{
					OutError = FString::Printf(TEXT("镜头序号 %d 无效。"), Item.ShotIndex);
					return false;
				}
				Shot = &Shots[Item.ShotIndex];
			}

			const FString NameTemplate = Exporter->GetAssetNameTemplate(Item);
			FString AssetName;
			FString NameError;
			if (!ExpandAssetName(NameTemplate, *Take, Shot, AssetName, NameError))
			{
				OutError = FString::Printf(TEXT("资产名模板 '%s'：%s"), *NameTemplate, *NameError);
				return false;
			}

			FFlowHMRExportOutput Output = MakeOutput(Folder, AssetName, Item);
			bool bNameUsed = false;
			UsedNames.Add(AssetName, &bNameUsed);
			if (bNameUsed && Output.Status != EFlowHMRExportOutputStatus::Blocked)
			{
				Output.Status = EFlowHMRExportOutputStatus::Blocked;
				Output.BlockedReason = TEXT("与同一 Take 的其它导出项重名（资产名模板可能缺少镜头占位符）");
			}
			OutOutputs.Add(MoveTemp(Output));
		}
		return true;
	}

	/** 根据错误设置成功标记，并把错误写入日志。 */
	void FinishResult(FFlowHMRExportResult& Result)
	{
		Result.bSucceeded = Result.Errors.IsEmpty();
		for (const FString& Error : Result.Errors)
		{
			UE_LOG(LogFlowHMRCameraTakeTools, Error, TEXT("%s：%s"), Result.Take ? *Result.Take->GetPathName() : TEXT("导出"), *Error);
		}
	}

	/** 按计划导出。有导出项无法写入时整个不导出。 */
	FFlowHMRExportResult ExportPlanned(UFlowHMRCameraTake* Take, const UFlowHMRCameraTakeExporter& Exporter, const TArray<FFlowHMRExportOutput>& Outputs)
	{
		FFlowHMRExportResult Result;
		Result.Take = Take;
		for (const FFlowHMRExportOutput& Output : Outputs)
		{
			if (Output.Status == EFlowHMRExportOutputStatus::Blocked)
			{
				Result.Errors.Add(FString::Printf(TEXT("%s：%s"), *Output.GetPackageName(), *Output.BlockedReason));
			}
		}

		if (Result.Errors.IsEmpty())
		{
			// 每个导出项放进资产包后的资产，失败为空；供依赖它的导出项使用。
			TArray<UObject*> Created;
			Created.Init(nullptr, Outputs.Num());
			for (int32 OutputIndex = 0; OutputIndex < Outputs.Num(); ++OutputIndex)
			{
				const FFlowHMRExportOutput& Output = Outputs[OutputIndex];
				const FString PackageName = Output.GetPackageName();

				TArray<UObject*> Dependencies;
				for (const int32 Dependency : Output.Item.DependsOn)
				{
					// BuildPlan 已保证依赖项排在前面。
					Dependencies.Add(Created[Dependency]);
				}
				if (Dependencies.Contains(nullptr))
				{
					Result.Errors.Add(FString::Printf(TEXT("%s 依赖的导出项生成失败，未生成。"), *PackageName));
					continue;
				}

				UObject* Asset = Exporter.CreateAssetWithDependencies(*Take, Output.Item, Dependencies, GetTransientPackage());
				if (!Asset)
				{
					Result.Errors.Add(FString::Printf(TEXT("%s 生成失败。"), *PackageName));
					continue;
				}
				if (Asset->GetClass() != Output.Item.AssetClass)
				{
					Result.Errors.Add(FString::Printf(TEXT("%s 生成的是 %s，应为 %s。"), *PackageName, *Asset->GetClass()->GetName(), *Output.Item.AssetClass->GetName()));
					FlowHMR::Bake::DiscardObject(Asset);
					continue;
				}
				if (UFlowHMRCameraBakeLibrary::MoveToAssetPackage(Asset, Output.PackagePath, Output.AssetName))
				{
					Result.Assets.Add(Asset);
					Created[OutputIndex] = Asset;
				}
				else
				{
					Result.Errors.Add(FString::Printf(TEXT("%s 写入失败。"), *PackageName));
				}
			}
		}

		FinishResult(Result);
		return Result;
	}

	/** 每行一条，最多 MaxListedLines 行，其余计数。 */
	FString ListLines(const TArray<FString>& Lines)
	{
		FString Text;
		for (int32 Index = 0; Index < Lines.Num() && Index < MaxListedLines; ++Index)
		{
			Text += Lines[Index] + TEXT("\n");
		}
		if (Lines.Num() > MaxListedLines)
		{
			Text += FString::Printf(TEXT("……另有 %d 项\n"), Lines.Num() - MaxListedLines);
		}
		return Text;
	}

	/** 有界面时弹出通知；失败时附带打开 Output Log 的链接。 */
	void Notify(const FText& Text, bool bSuccess)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		FNotificationInfo Info(Text);
		Info.bFireAndForget = true;
		Info.bUseSuccessFailIcons = true;
		Info.ExpireDuration = bSuccess ? 5.f : 10.f;
		if (!bSuccess)
		{
			Info.Hyperlink = FSimpleDelegate::CreateLambda([]()
			{
				FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("OutputLog")));
			});
			Info.HyperlinkText = LOCTEXT("ShowOutputLog", "打开 Output Log");
		}
		if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}

	/** 为每个 Take 建立导出计划。返回阻止导出的问题（无法写入、两个 Take 写同一资产），并收集将被替换的资产。 */
	TArray<FString> PlanBatch(const TArray<UFlowHMRCameraTake*>& Takes, const UFlowHMRCameraTakeExporter& Exporter, TArray<FTakePlan>& OutPlans, TArray<FString>& OutReplaced)
	{
		TArray<FString> Problems;
		TMap<FString, const UFlowHMRCameraTake*> Writers;
		for (UFlowHMRCameraTake* Take : Takes)
		{
			FTakePlan& Plan = OutPlans.AddDefaulted_GetRef();
			Plan.Take = Take;
			FString Error;
			if (!BuildPlan(Take, &Exporter, Plan.Outputs, Error))
			{
				Problems.Add(FString::Printf(TEXT("%s：%s"), *Take->GetName(), *Error));
				continue;
			}

			for (const FFlowHMRExportOutput& Output : Plan.Outputs)
			{
				const FString PackageName = Output.GetPackageName();
				if (Output.Status == EFlowHMRExportOutputStatus::Blocked)
				{
					Problems.Add(FString::Printf(TEXT("%s：%s"), *PackageName, *Output.BlockedReason));
				}
				else if (const UFlowHMRCameraTake* const* OtherWriter = Writers.Find(PackageName))
				{
					Problems.Add(FString::Printf(TEXT("%s 会同时由 %s 和 %s 导出"), *PackageName, *(*OtherWriter)->GetName(), *Take->GetName()));
				}
				else
				{
					Writers.Add(PackageName, Take);
					if (Output.Status == EFlowHMRExportOutputStatus::Replaces)
					{
						OutReplaced.Add(PackageName);
					}
				}
			}
		}
		return Problems;
	}

	/** 替换前确认。用户拒绝或无法询问时返回 false。 */
	bool ConfirmReplace(const TArray<FString>& Replaced)
	{
		if (Replaced.IsEmpty())
		{
			return true;
		}
		if (!CanPrompt())
		{
			UE_LOG(LogFlowHMRCameraTakeTools, Error, TEXT("需要替换 %d 个已有资产，但无法弹窗确认，未导出。"), Replaced.Num());
			return false;
		}

		const FText Message = FText::Format(
			LOCTEXT("ConfirmReplace", "将替换以下 {0} 个已有资产，不可撤销，打开中的编辑器会被关闭：\n\n{1}\n是否继续？"),
			Replaced.Num(), FText::FromString(ListLines(Replaced)));
		return FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, Message, LOCTEXT("ConfirmReplaceTitle", "替换已有资产")) == EAppReturnType::Yes;
	}

	/** 记录并通知一批导出的结果。 */
	void ReportBatch(const TArray<FFlowHMRExportResult>& Results, const FText& Kind, bool bSave, bool bSaved)
	{
		int32 NumAssets = 0;
		TArray<FString> FailedTakes;
		for (const FFlowHMRExportResult& Result : Results)
		{
			NumAssets += Result.Assets.Num();
			if (!Result.bSucceeded)
			{
				FailedTakes.Add(Result.Take ? Result.Take->GetName() : FString());
			}
		}

		FText Summary = FailedTakes.IsEmpty()
			? FText::Format(LOCTEXT("ExportSucceeded", "已导出 {0} 个 Take 的{1}，共 {2} 个资产。"), Results.Num(), Kind, NumAssets)
			: FText::Format(LOCTEXT("ExportFailed", "{0}/{1} 个 Take 的{2}导出失败：{3}"),
				FailedTakes.Num(), Results.Num(), Kind, FText::FromString(FString::Join(FailedTakes, TEXT("，"))));
		if (bSave && !bSaved)
		{
			Summary = FText::Format(LOCTEXT("SaveFailed", "{0}\n部分资产未能保存。"), Summary);
		}
		else if (!bSave && NumAssets > 0)
		{
			Summary = FText::Format(LOCTEXT("NotSaved", "{0}\n资产尚未保存。"), Summary);
		}

		UE_LOG(LogFlowHMRCameraTakeTools, Display, TEXT("%s"), *Summary.ToString());
		Notify(Summary, FailedTakes.IsEmpty() && (!bSave || bSaved));
	}

	/** 可选的导出器：UFlowHMRCameraTakeExporter 的非抽象 C++ 子类。 */
	TArray<UClass*> GetExporterClasses()
	{
		TArray<UClass*> Classes;
		GetDerivedClasses(UFlowHMRCameraTakeExporter::StaticClass(), Classes, /*bRecursive*/ true);
		Classes.RemoveAll([](const UClass* Class)
		{
			return !Class->IsNative() || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_HideDropDown);
		});
		return Classes;
	}

	/** 导出器的显示名。 */
	FText GetExporterName(const UClass* Class)
	{
		const FText Name = Class->GetDefaultObject<UFlowHMRCameraTakeExporter>()->GetExportTypeName();
		return Name.IsEmpty() ? Class->GetDisplayNameText() : Name;
	}

	/**
	 * 导出设置窗口：选择导出器，编辑其设置，选择是否保存。
	 * 用户取消时返回空；InitialClass 为空时默认选第一个导出器。
	 */
	TStrongObjectPtr<UFlowHMRCameraTakeExporter> ShowExportDialog(int32 NumTakes, UClass* InitialClass, bool& bOutSave)
	{
		struct FChoice
		{
			UClass* Class = nullptr;
			FText Name;
		};
		struct FState
		{
			TArray<TSharedPtr<FChoice>> Choices;
			TSharedPtr<FChoice> Selected;
			/** 每种导出器一个实例，来回切换时保留已改的设置。 */
			TMap<UClass*, TStrongObjectPtr<UFlowHMRCameraTakeExporter>> Exporters;
			TSharedPtr<IDetailsView> DetailsView;
			bool bSave = false;
			bool bConfirmed = false;

			UFlowHMRCameraTakeExporter* GetExporter(UClass* Class)
			{
				if (const TStrongObjectPtr<UFlowHMRCameraTakeExporter>* Found = Exporters.Find(Class))
				{
					return Found->Get();
				}
				UFlowHMRCameraTakeExporter* Exporter = NewObject<UFlowHMRCameraTakeExporter>(GetTransientPackage(), Class);
				Exporters.Add(Class, TStrongObjectPtr<UFlowHMRCameraTakeExporter>(Exporter));
				return Exporter;
			}
		};

		const TSharedRef<FState> State = MakeShared<FState>();
		for (UClass* Class : GetExporterClasses())
		{
			State->Choices.Add(MakeShared<FChoice>(FChoice{ Class, GetExporterName(Class) }));
		}
		if (State->Choices.IsEmpty())
		{
			UE_LOG(LogFlowHMRCameraTakeTools, Error, TEXT("没有可用的导出器。"));
			return {};
		}
		State->Choices.Sort([](const TSharedPtr<FChoice>& A, const TSharedPtr<FChoice>& B) { return A->Name.CompareTo(B->Name) < 0; });
		State->Selected = State->Choices[0];
		for (const TSharedPtr<FChoice>& Choice : State->Choices)
		{
			if (Choice->Class == InitialClass)
			{
				State->Selected = Choice;
			}
		}

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		State->DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
		State->DetailsView->SetObject(State->GetExporter(State->Selected->Class));

		const TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(FText::Format(LOCTEXT("ExportWindowTitle", "导出 FlowHMR Take（{0} 个）"), NumTakes))
			.SizingRule(ESizingRule::UserSized)
			.ClientSize(FVector2D(520.f, 520.f))
			.SupportsMinimize(false)
			.SupportsMaximize(false);
		const TWeakPtr<SWindow> WeakWindow = Window;

		Window->SetContent
		(
			SNew(SVerticalBox)

			// 导出类型
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ExportType", "导出类型"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SComboBox<TSharedPtr<FChoice>>)
					.OptionsSource(&State->Choices)
					.InitiallySelectedItem(State->Selected)
					.OnGenerateWidget_Lambda([](TSharedPtr<FChoice> Choice)
					{
						return SNew(STextBlock).Text(Choice->Name);
					})
					.OnSelectionChanged_Lambda([State](TSharedPtr<FChoice> Choice, ESelectInfo::Type)
					{
						if (Choice)
						{
							State->Selected = Choice;
							State->DetailsView->SetObject(State->GetExporter(Choice->Class));
						}
					})
					[
						SNew(STextBlock)
						.Text_Lambda([State]() { return State->Selected->Name; })
					]
				]
			]

			// 导出器设置
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(8.f, 0.f)
			[
				State->DetailsView.ToSharedRef()
			]

			// 保存和按钮
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([State]() { return State->bSave ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([State](ECheckBoxState NewState) { State->bSave = NewState == ECheckBoxState::Checked; })
					[
						SNew(STextBlock)
						.Text(LOCTEXT("SaveAfterExport", "导出后保存"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8.f, 0.f)
				[
					SNew(SPrimaryButton)
					.Text(LOCTEXT("Export", "导出"))
					.OnClicked_Lambda([State, WeakWindow]()
					{
						State->bConfirmed = true;
						if (const TSharedPtr<SWindow> PinnedWindow = WeakWindow.Pin())
						{
							PinnedWindow->RequestDestroyWindow();
						}
						return FReply::Handled();
					})
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("Cancel", "取消"))
					.OnClicked_Lambda([WeakWindow]()
					{
						if (const TSharedPtr<SWindow> PinnedWindow = WeakWindow.Pin())
						{
							PinnedWindow->RequestDestroyWindow();
						}
						return FReply::Handled();
					})
				]
			]
		);

		TSharedPtr<SWindow> ParentWindow;
		if (FModuleManager::Get().IsModuleLoaded("MainFrame"))
		{
			ParentWindow = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame").GetParentWindow();
		}
		FSlateApplication::Get().AddModalWindow(Window, ParentWindow, false);

		State->DetailsView->SetObject(nullptr);
		if (!State->bConfirmed)
		{
			return {};
		}
		bOutSave = State->bSave;
		return State->Exporters.FindChecked(State->Selected->Class);
	}
}

// ---- 导出 ----

TArray<FFlowHMRExportResult> UFlowHMRCameraTakeTools::ExportTakesInEditor(const TArray<UObject*>& Assets, TSubclassOf<UFlowHMRCameraTakeExporter> ExporterClass)
{
	using namespace FlowHMR::TakeTools;

	TArray<FFlowHMRExportResult> Results;
	const TArray<UFlowHMRCameraTake*> Takes = FilterTakes(Assets);
	if (Takes.IsEmpty())
	{
		UE_LOG(LogFlowHMRCameraTakeTools, Warning, TEXT("没有可导出的 Take。"));
		Notify(LOCTEXT("NoTakes", "没有选中 FlowHMR 相机 Take。"), /*bSuccess*/ false);
		return Results;
	}

	// 导出器在整批导出期间保持引用，避免被 GC。
	TStrongObjectPtr<UFlowHMRCameraTakeExporter> Exporter;
	bool bSave = false;
	if (CanPrompt())
	{
		Exporter = ShowExportDialog(Takes.Num(), ExporterClass, bSave);
		if (!Exporter)
		{
			return Results;
		}
	}
	else
	{
		if (!ExporterClass || ExporterClass->HasAnyClassFlags(CLASS_Abstract))
		{
			UE_LOG(LogFlowHMRCameraTakeTools, Error, TEXT("无界面运行时必须指定非抽象的导出器类。"));
			return Results;
		}
		Exporter.Reset(NewObject<UFlowHMRCameraTakeExporter>(GetTransientPackage(), ExporterClass));
	}
	const FText Kind = FlowHMR::TakeTools::GetExporterName(Exporter->GetClass());

	TArray<FTakePlan> Plans;
	TArray<FString> Replaced;
	const TArray<FString> Problems = PlanBatch(Takes, *Exporter, Plans, Replaced);
	if (!Problems.IsEmpty())
	{
		for (const FString& Problem : Problems)
		{
			UE_LOG(LogFlowHMRCameraTakeTools, Error, TEXT("%s"), *Problem);
		}
		if (CanPrompt())
		{
			const FText Message = FText::Format(LOCTEXT("BatchBlocked", "未导出任何{0}：\n\n{1}"), Kind, FText::FromString(ListLines(Problems)));
			FMessageDialog::Open(EAppMsgType::Ok, Message, LOCTEXT("BatchBlockedTitle", "无法导出"));
		}
		return Results;
	}
	if (!Plans.ContainsByPredicate([](const FTakePlan& Plan) { return !Plan.Outputs.IsEmpty(); }))
	{
		const FText Message = FText::Format(LOCTEXT("NothingToExport", "选中的 Take 没有可导出的{0}。"), Kind);
		UE_LOG(LogFlowHMRCameraTakeTools, Warning, TEXT("%s"), *Message.ToString());
		Notify(Message, /*bSuccess*/ false);
		return Results;
	}
	if (!ConfirmReplace(Replaced))
	{
		return Results;
	}

	FScopedSlowTask SlowTask(static_cast<float>(Plans.Num()), FText::Format(LOCTEXT("Exporting", "正在导出{0}……"), Kind));
	SlowTask.MakeDialogDelayed(0.5f);
	for (const FTakePlan& Plan : Plans)
	{
		SlowTask.EnterProgressFrame(1.f, FText::FromString(Plan.Take->GetName()));
		Results.Add(ExportPlanned(Plan.Take, *Exporter, Plan.Outputs));
	}

	bool bSaved = true;
	if (bSave)
	{
		TArray<UObject*> ExportedAssets;
		for (const FFlowHMRExportResult& Result : Results)
		{
			for (UObject* Asset : Result.Assets)
			{
				ExportedAssets.Add(Asset);
			}
		}
		bSaved = SaveAssets(ExportedAssets);
	}

	ReportBatch(Results, Kind, bSave, bSaved);
	return Results;
}

bool UFlowHMRCameraTakeTools::PreviewExport(UFlowHMRCameraTake* Take, const UFlowHMRCameraTakeExporter* Exporter, TArray<FFlowHMRExportOutput>& OutOutputs, FString& OutError)
{
	return FlowHMR::TakeTools::BuildPlan(Take, Exporter, OutOutputs, OutError);
}

FFlowHMRExportResult UFlowHMRCameraTakeTools::ExportTake(UFlowHMRCameraTake* Take, const UFlowHMRCameraTakeExporter* Exporter)
{
	TArray<FFlowHMRExportOutput> Outputs;
	FString Error;
	if (!FlowHMR::TakeTools::BuildPlan(Take, Exporter, Outputs, Error))
	{
		FFlowHMRExportResult Result;
		Result.Take = Take;
		Result.Errors.Add(Error);
		FlowHMR::TakeTools::FinishResult(Result);
		return Result;
	}
	return FlowHMR::TakeTools::ExportPlanned(Take, *Exporter, Outputs);
}

// ---- 通用 ----

TArray<UFlowHMRCameraTake*> UFlowHMRCameraTakeTools::FilterTakes(const TArray<UObject*>& Assets)
{
	TArray<UFlowHMRCameraTake*> Takes;
	for (UObject* Asset : Assets)
	{
		if (UFlowHMRCameraTake* Take = Cast<UFlowHMRCameraTake>(Asset))
		{
			Takes.AddUnique(Take);
		}
	}
	return Takes;
}

FString UFlowHMRCameraTakeTools::GetExportBaseName(const UFlowHMRCameraTake* Take)
{
	return Take ? FlowHMR::Naming::GetTakeBaseName(Take->GetName()) : FString();
}

FString UFlowHMRCameraTakeTools::GetExportFolder(const UFlowHMRCameraTake* Take, const FDirectoryPath& OutputFolder)
{
	FString Folder = OutputFolder.Path.TrimStartAndEnd();
	if (Folder.IsEmpty() && Take)
	{
		Folder = FPackageName::GetLongPackagePath(Take->GetPackage()->GetName());
	}
	while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
	{
		Folder.LeftChopInline(1);
	}
	return Folder;
}

bool UFlowHMRCameraTakeTools::SaveAssets(const TArray<UObject*>& Assets)
{
	TArray<UPackage*> Packages;
	for (const UObject* Asset : Assets)
	{
		if (Asset)
		{
			Packages.AddUnique(Asset->GetPackage());
		}
	}
	if (Packages.IsEmpty())
	{
		return true;
	}

	TArray<UPackage*> FailedPackages;
	const FEditorFileUtils::EPromptReturnCode ReturnCode = FEditorFileUtils::PromptForCheckoutAndSave(Packages,
		/*bCheckDirty*/ false, /*bPromptToSave*/ false, &FailedPackages);
	for (const UPackage* Failed : FailedPackages)
	{
		UE_LOG(LogFlowHMRCameraTakeTools, Error, TEXT("无法保存 %s。"), *Failed->GetName());
	}
	return ReturnCode == FEditorFileUtils::PR_Success && FailedPackages.IsEmpty();
}

#undef LOCTEXT_NAMESPACE
