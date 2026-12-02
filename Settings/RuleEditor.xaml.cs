using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Windows.ApplicationModel.Resources;
using Kobachi.AutoAwake.Models;

namespace Kobachi.AutoAwake;

/// <summary>Provides a dialog for configuring an application-specific sleep prevention rule.</summary>
public sealed partial class ApplicationDialog : ContentDialog {
	/// <summary>Provides the application rules used to check for duplicate names.</summary>
	private readonly AwakeSettings settings;

	/// <summary>Identifies the rule being edited when checking for duplicate names.</summary>
	private readonly ApplicationSettings application;

	/// <summary>Tracks whether the dialog controls have been initialized.</summary>
	private bool initialized;

	/// <summary>Initializes the dialog with a copy of the application rule's current values.</summary>
	public ApplicationDialog(AwakeSettings settings, ApplicationSettings application) {
		this.settings = settings;
		this.application = application;
		InitializeComponent();
		NameInput.Text = application.SectionName;
		PathInput.Text = application.Path;
		ActionInput.SelectedIndex = application.ActionIndex;
		VisibleInput.IsChecked = application.VisibleWindowOnly;
		initialized = true;
		ValidateName();
	}

	/// <summary>Gets the name entered for the application rule.</summary>
	public string ApplicationName => NameInput.Text;

	/// <summary>Gets the selected sleep-prevention action.</summary>
	public SleepPreventionAction Action => ActionInput.SelectedIndex switch {
		0 => SleepPreventionAction.NoSleep,
		1 => SleepPreventionAction.KeepDisplay,
		2 => SleepPreventionAction.KeepUnlocked,
		_ => throw new InvalidOperationException("Invalid sleep prevention action.")
	};

	/// <summary>Gets whether the rule requires a visible window.</summary>
	public bool VisibleWindowOnly => VisibleInput.IsChecked == true;

	/// <summary>Validates name changes after the dialog controls are initialized.</summary>
	private void NameInput_TextChanged(object sender, TextChangedEventArgs args) {
		if (initialized) ValidateName();
	}

	/// <summary>Displays name validation errors and enables confirmation only for valid names.</summary>
	private void ValidateName() {
		var name = NameInput.Text;
		var error = !AwakeSettings.IsValidSectionName(name) ? "ApplicationNameInvalid" :
			settings.IsSectionInUse(name, application) ? "ApplicationNameDuplicate" : null;
		NameError.Text = error is null ? "" : new ResourceLoader().GetString(error);
		NameError.Visibility = error is null ? Visibility.Collapsed : Visibility.Visible;
		IsPrimaryButtonEnabled = error is null;
	}
}
