<?php

use LAM\PROFILES\AccountProfilePersistenceManager;
use LAM\REMOTE\Remote;
use LAM\REMOTE\RemoteServerConfiguration;
use LAM\TYPES\TypeManager;
use function LAM\TYPES\getScopeFromTypeId;
use LAM\TYPES\ConfiguredType;

/*

	This code is part of LDAP Account Manager (http://www.ldap-account-manager.org/)
	Copyright (C) 2003 - 2006  Tilo Lutz
    Copyright (C) 2005 - 2026  Roland Gruber

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program; if not, write to the Free Software
	Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

/**
 * Manages Unix accounts for users and hosts.
 *
 * @package modules
 *
 * @author Tilo Lutz
 * @author Roland Gruber
 * @author Michael Duergner
 * @author Thomas Manninger
 */

/**
 * Manages the object class "posixAccount" for users and hosts.
 *
 * @package modules
 */
class posixAccount extends baseModule implements passwordService, AccountStatusProvider {

	// Variables
	/** delimiter for lamdaemon commands */
	private static string $SPLIT_DELIMITER = "###x##y##x###";

	/**
	 * ID for locked password status.
	 */
	private const string STATUS_PASSWORD_LOCKED = "POSIX_ACCOUNT_PASSWORD_LOCKED";

	/**
	 * ID for removing Unix groups of user.
	 */
	private const string STATUS_REMOVE_UNIX_GROUPS = "POSIX_ACCOUNT_REMOVE_UNIX_GROUPS";

	/**
	 * ID for removing group of names groups of user.
	 */
	private const string STATUS_REMOVE_GON_GROUPS = "POSIX_ACCOUNT_REMOVE_GON_GROUPS";

	/**
	 * Marker for GID number to create a group with the same name
	 */
	private const string CREATE_GROUP_WITH_SAME_NAME = '*create_group_with_same_name*';

	/* These two variables keep an array of groups the user is also member of. */
	/** @var string[] $groups current group list */
	private array $groups = [];
	/** @var string[] $groups_orig original group list */
	private array $groups_orig = [];

	/* list of group of names that the user is member of */
	/** @var string[] $gonList current group of names list */
	private array $gonList = [];
	/** @var string[] $gonList_orig original group of names list */
	private array $gonList_orig = [];
	/** @var string[] $lamdaemonServers lamdaemon servers */
	private array $lamdaemonServers = [];
	/** @var string[][]|null $groupCache cache for group objects */
	private ?array $groupCache = null;
	/** @var array<string, array<string, string[]|string>>|null $gonCache cache for group of names objects */
	private ?array $gonCache = null;
	/** clear text password */
	private ?string $clearTextPassword = null;
	/** @var string[]|null $cachedUIDList caches the list of known UIDs */
	private ?array $cachedUIDList = null;
	/** @var array<string, string>|null $cachedUserNameList caches the list of known user names */
	private ?array $cachedUserNameList = null;

	/** @var array<string, string> $umlautReplacements replacements for common umlauts */
	private array $umlautReplacements = [
		'ä' => 'ae', 'Ä' => 'Ae', 'ö' => 'oe', 'Ö' => 'Oe', 'ü' => 'ue', 'Ü' => 'Ue',
		'ß' => 'ss', 'é' => 'e', 'è' => 'e', 'ô' => 'o', 'ç' => 'c'
	];

	/**
	 * {@inheritDoc}
	 */
	protected function load_Messages(): void {
		// error messages for input checks
		$this->messages['minUID'][0] = ['ERROR', _('Users') . ': &nbsp;' . _('Minimum UID number'), _("Minimum UID number is invalid!")];
		$this->messages['maxUID'][0] = ['ERROR', _('Users') . ': &nbsp;' . _('Maximum UID number'), _("Maximum UID number is invalid!")];
		$this->messages['minMachine'][0] = ['ERROR', _('Hosts') . ': &nbsp;' . _('Minimum UID number'), _("Minimum UID number is invalid!")];
		$this->messages['maxMachine'][0] = ['ERROR', _('Hosts') . ': &nbsp;' . _('Maximum UID number'), _("Maximum UID number is invalid!")];
		$this->messages['cmp_UID'][0] = ['ERROR', _('Users') . ': &nbsp;' . _('Maximum UID number'), _("Maximum UID number must be greater than minimum UID number!")];
		$this->messages['cmp_Machine'][0] = ['ERROR', _('Hosts') . ': &nbsp;' . _('Maximum UID number'), _("Maximum UID number must be greater than minimum UID number!")];
		$this->messages['cmp_both'][0] = ['ERROR', _('UID ranges for Unix accounts'), _("The UID ranges for users and hosts overlap! This is a problem because LAM uses the highest UID in use + 1 for new accounts. Please set the minimum UID to equal values or use independent ranges.")];
		$this->messages['homeDirectory'][0] = ['ERROR', _('Home directory'), _('Homedirectory contains invalid characters.')];
		$this->messages['homeDirectory'][1] = ['INFO', _('Home directory'), _('Replaced $user or $group in homedir.')];
		$this->messages['homeDirectory'][2] = ['ERROR', _('Account %s:') . ' posixAccount_homedir', _('Homedirectory contains invalid characters.')];
		$this->messages['homeDirectory'][3] = ['INFO', _('Home directory'), _('Home directory changed. To keep home directory you have to run the following command as root: \'mv %s %s\'')];
		$this->messages['homeDirectory'][4] = ['ERROR', _('Account %s:') . ' posixAccount_createHomeDir', _('Invalid remote server name.')];
		$this->messages['uidNumber'][1] = ['ERROR', _('ID-Number'), _('No free ID-Number!')];
		$this->messages['uidNumber'][2] = ['WARN', _('ID-Number'), _('It is possible that this ID-number is reused. This can cause several problems because files with old permissions might still exist. To avoid this warning set maxUID to a higher value.')];
		$this->messages['uidNumber'][3] = ['ERROR', _('ID-Number'), _('ID is already in use')];
		$this->messages['uidNumber'][4] = ['ERROR', _('Account %s:') . ' posixAccount_uid', _('UID must be a number. It has to be inside the UID range which is defined in your configuration profile.')];
		$this->messages['uidNumber'][5] = ['INFO', _('UID number'), _('UID number has changed. To keep file ownership you have to run the following command as root: \'find / -uid %s -exec chown %s {} \;\'')];
		$this->messages['userPassword'][0] = ['ERROR', _('Password'), _('Please enter the same password in both password fields.')];
		$this->messages['userPassword'][1] = ['ERROR', _('Password'), _('Password contains invalid characters. Valid characters are:') . ' a-z, A-Z, 0-9 and #*,.;:_-+!%&/|?{[()]}=@$ §°!'];
		$this->messages['userPassword'][4] = ['ERROR', _('Account %s:') . ' posixAccount_password', _('Password contains invalid characters. Valid characters are:') . ' a-z, A-Z, 0-9 and #*,.;:_-+!%&/|?{[()]}=@$ §°!'];
		$this->messages['uid'][0] = ['INFO', _('UID'), _('UID has changed. Do you want to change home directory?')];
		$this->messages['uid'][1] = ['WARN', _('User name'), _('You are using capital letters. This can cause problems because Windows is not case-sensitive.')];
		$this->messages['uid'][2] = ['ERROR', _('User name'), _('User name contains invalid characters. Valid characters are: a-z, A-Z, 0-9 and .-_ !')];
		$this->messages['uid'][3] = ['WARN', _('Host name'), _('You are using capital letters. This can cause problems because Windows is not case-sensitive.')];
		$this->messages['uid'][4] = ['ERROR', _('Host name'), _('Host name contains invalid characters. Valid characters are: a-z, A-Z, 0-9 and .-_ !')];
		$this->messages['uid'][5] = ['WARN', _('User name'), _('User name in use (%s). Selected next free user name.')];
		$this->messages['uid'][6] = ['WARN', _('Host name'), _('Host name in use (%s). Selected next free host name.')];
		$this->messages['uid'][7] = ['ERROR', _('Account %s:') . ' posixAccount_userName', _('User name contains invalid characters. Valid characters are: a-z, A-Z, 0-9 and .-_ !')];
		$this->messages['uid'][8] = ['ERROR', _('Account %s:') . ' posixAccount_hostName', _('Host name contains invalid characters. Valid characters are: a-z, A-Z, 0-9 and .-_ !')];
		$this->messages['uid'][9] = ['WARN', _('Account %s:') . ' posixAccount_userName', _('User name already exists!') . ' ' . _('You might want to use %s instead of %s.') . ' %s'];
		$this->messages['uid'][10] = ['WARN', _('Account %s:') . ' posixAccount_hostName', _('Host name already exists!') . ' ' . _('You might want to use %s instead of %s.') . ' %s'];
		$this->messages['gidNumber'][0] = ['ERROR', _('Account %s:') . ' posixAccount_group', _('LAM was unable to find a group with this name!')];
		$this->messages['gidNumber'][1] = ['ERROR', _('Account %s:') . ' posixAccount_group', _('This GID number is invalid! Please provide either a number or a group name.')];
		$this->messages['gidNumber'][2] = ['INFO', _('GID number'), _('GID number has changed. To keep file ownership you have to run the following command as root: \'find / -gid %s -uid %s -exec chgrp %s {} \;\'')];
		$this->messages['gecos'][0] = ['ERROR', _('Account %s:') . ' posixAccount_gecos', _('This gecos value is invalid!')];
		$this->messages['shell'][0] = ['ERROR', _('Account %s:') . ' posixAccount_shell', _('This login shell is invalid!')];
		$this->messages['passwordDisabled'][0] = ['ERROR', _('Account %s:') . ' posixAccount_passwordDisabled', _('This value can only be "true" or "false".')];
		$this->messages['cn'][0] = ['ERROR', _('Common name'), _('Please enter a valid common name!')];
		$this->messages['cn'][1] = ['ERROR', _('Account %s:') . ' posixAccount_cn', _('Please enter a valid common name!')];
		$this->messages['sambaIDPoolDN'][0] = ['ERROR', _('Samba ID pool DN'), _('This is not a valid DN!')];
		$this->messages['windowsIDPoolDN'][0] = ['ERROR', _('Windows domain info DN'), _('This is not a valid DN!')];
	}

	/**
	 * {@inheritDoc}
	 */
	public function can_manage(): bool {
		return in_array($this->get_scope(), ['user', 'host']);
	}

	/**
	 * {@inheritDoc}
	 */
	public function get_metaData(): array {
		$return = [];
		// icon
		$return['icon'] = 'tux.svg';
		// user specific data
		if ($this->get_scope() == "user") {
			// LDAP filter
			$return["ldap_filter"] = ['or' => "(objectClass=posixAccount)", 'and' => "(!(uid=*$))"];
			// module dependencies
			$return['dependencies'] = ['depends' => [], 'conflicts' => []];
		}
		elseif ($this->get_scope() == "host") {
			// LDAP filter
			$return["ldap_filter"] = ['or' => "(objectClass=posixAccount)"];
			// module dependencies
			$return['dependencies'] = ['depends' => [], 'conflicts' => []];
		}
		// alias name
		$return["alias"] = _("Unix");
		// RDN attributes
		$return["RDN"] = ["uid" => "high", "cn" => "low"];
		// managed object classes
		$return['objectClasses'] = ['posixAccount'];
		// LDAP aliases
		$return['LDAPaliases'] = ['commonName' => 'cn', 'userid' => 'uid'];
		// managed attributes
		$return['attributes'] = ['uid', 'uidNumber', 'gidNumber',
			'loginShell', 'gecos', 'INFO.userPasswordClearText'];
		if ($this->get_scope() == "user") {
			// self-service search attributes
			$return['selfServiceSearchAttributes'] = ['uid'];
			// self-service field settings
			$return['selfServiceFieldSettings'] = [
				'password' => _('Password'),
				'cn' => _('Common name'),
				'loginShell' => _('Login shell'),
				'syncWindowsPassword' => _('Sync Unix password with Windows password'),
				'unixgroups' => _('Groups (read-only)')
			];
			// possible self-service read-only fields
			$return['selfServiceReadOnlyFields'] = ['cn', 'loginShell'];
			// self-service configuration settings
			$selfServiceContainer = new htmlResponsiveRow();
			$selfServiceContainer->add(new htmlResponsiveSelect('posixAccount_pwdHash', getSupportedHashTypes(),
				['CRYPT-SHA512'], _("Password hash type"), ['pwdHash', static::class]));
			$selfServiceContainer->add(new htmlResponsiveInputTextarea('posixAccount_shells', implode("\r\n", $this->getShells()), 30, 4, _('Login shells'), ['loginShells', static::class]));
			$selfServiceContainer->add(new htmlResponsiveInputField(_('Group DN'), 'posixAccount_groupDn', '', ['groupDn', static::class]));
			$selfServiceContainer->add(new htmlResponsiveInputCheckbox('posixAccount_useOldPwd', false, _('Password change with old password'), ['useOldPwd', static::class]));
			$return['selfServiceSettings'] = $selfServiceContainer;
		}
		// profile checks
		$return['profile_checks']['posixAccount_homeDirectory'] = ['type' => 'ext_preg', 'regex' => 'homeDirectory',
			'error_message' => $this->messages['homeDirectory'][0]];
		// profile mappings
		$return['profile_mappings'] = [
			'posixAccount_loginShell' => 'loginShell'
		];
		// upload
		$return['upload_preDepends'] = ['inetOrgPerson'];
		// user specific upload options
		if (($this->get_scope() == 'user') && isLoggedIn()) {
			$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
			$lamdaemonOptions = [];
			foreach ($lamdaemonServers as $lamdaemonServer) {
				$lamdaemonOptions[] = $lamdaemonServer->getServer();
			}
			$return['upload_columns'] = [
				[
					'name' => 'posixAccount_userName',
					'description' => _('User name'),
					'help' => 'uidUser',
					'example' => _('smiller'),
					'required' => true,
					'unique' => true
				],
				[
					'name' => 'posixAccount_uid',
					'description' => _('UID number'),
					'help' => 'uidNumber',
					'example' => '1234'
				],
				[
					'name' => 'posixAccount_group',
					'description' => _('Primary group'),
					'help' => 'group_upload',
					'example' => _('users'),
					'required' => true
				],
				[
					'name' => 'posixAccount_additionalGroups',
					'description' => _('Additional groups'),
					'help' => 'addgroup_upload',
					'example' => _('group01,group02')
				],
				[
					'name' => 'posixAccount_homedir',
					'description' => _('Home directory'),
					'help' => 'homeDirectory_upload',
					'example' => _('/home/smiller'),
					'default' => '/home/{posixAccount_userName}'
				],
			];
			if (!empty($lamdaemonOptions)) {
				$return['upload_columns'][] = [
					'name' => 'posixAccount_createHomeDir',
					'description' => _('Create home directory'),
					'help' => 'createhomedir',
					'example' => 'localhost',
					'values' => implode(', ', $lamdaemonOptions)
				];
			}
			$return['upload_columns'][] = [
				'name' => 'posixAccount_shell',
				'description' => _('Login shell'),
				'help' => 'loginShell',
				'example' => '/bin/bash',
				'values' => implode(", ", $this->getShells()),
				'default' => '/bin/bash'
			];
			if (self::areGroupOfNamesActive()) {
				$return['upload_columns'][] = [
					'name' => 'posixAccount_gon',
					'description' => _('Groups of names'),
					'help' => 'addgroup_upload',
					'example' => _('group01,group02')
				];
			}
		}
		// host specific upload options
		elseif ($this->get_scope() == 'host') {
			$return['upload_columns'] = [
				[
					'name' => 'posixAccount_hostName',
					'description' => _('Host name'),
					'help' => 'uidHost',
					'example' => _('pc01$'),
					'required' => true,
					'unique' => true
				],
				[
					'name' => 'posixAccount_uid',
					'description' => _('UID number'),
					'help' => 'uidNumber',
					'example' => '1234'
				],
				[
					'name' => 'posixAccount_group',
					'description' => _('Primary group'),
					'help' => 'group_upload',
					'example' => _('machines'),
					'required' => true
				],
			];
		}
		// available PDF fields
		$return['PDF_fields'] = ($this->get_scope() === 'host') ? ['uid' => _('Host name')] : ['uid' => _('User name')];
		$return['PDF_fields'] = array_merge($return['PDF_fields'], [
			'uidNumber' => _('UID number'),
			'gidNumber' => _('GID number'),
			'primaryGroup' => _('Primary group'),
			'additionalGroups' => _('Additional groups'),
			'homeDirectory' => _('Home directory'),
			'loginShell' => _('Login shell'),
			'userPassword' => _('Password')
		]);
		if (self::areGroupOfNamesActive()) {
			$return['PDF_fields']['gon'] = _('Groups of names');
		}
		// help Entries
		$return['help'] = [
			'autoAdd' => [
				"Headline" => _("Automatically add this extension"),
				"Text" => _("This will enable the extension automatically if this profile is loaded.")
			],
			'userNameSuggestion' => [
				"Headline" => _("User name suggestion"),
				"Text" => _("LAM will suggest a user name based on e.g. first and last name. Here you can specify the suggestion. %sn% will be replaced by the last name. @givenname@ will be replaced by the first character of first name. Only attributes of tab Personal may be used.")
					. '<br>' . _('Common examples are "@givenname@%sn%" or "%givenname%.%sn%".')
			],
			'hiddenOptions' => [
				"Headline" => _("Hidden options"),
				"Text" => _("The selected options will not be managed inside LAM. You can use this to reduce the number of displayed input fields.")
			],
			'primaryGroupAsSecondary' => [
				'Headline' => _('Set primary group as memberUid'),
				'Text' => _('Usually, users are not added to groups as memberUid if they have this group as primary group. If your application ignores primary groups then you can select this option to override this behaviour.')
			],
			'minMaxUser' => [
				'Headline' => _('UID number'),
				'Text' => _('These are the minimum and maximum numbers to use for user IDs when creating new user accounts. The range should be different from that of machines. New user accounts will always get the highest number in use plus one.')
			],
			'minMaxHost' => [
				'Headline' => _('UID number'),
				'Text' => _('These are the minimum and maximum numbers to use for machine IDs when creating new accounts for hosts. The range should be different from that of users. New host accounts will always get the highest number in use plus one.')
			],
			'pwdHash' => [
				"Headline" => _("Password hash type"),
				"Text" => _("LAM supports a large number of possibilities to generate the hash value of passwords. CRYPT-SHA512 and SSHA are the most common. We do not recommend to use plain text passwords unless passwords are hashed server-side.")
					. ' ' . _('K5KEY is only needed if you use Kerberos with smbk5pwd.')
			],
			'uidNumber' => [
				"Headline" => _("UID number"), 'attr' => 'uidNumber',
				"Text" => _("If empty UID number will be generated automatically.")
			],
			'group_upload' => [
				"Headline" => _("Primary group"),
				"Text" => _("The primary group for this account. You can insert a GID number or a group name.")
			],
			'addgroup_upload' => [
				"Headline" => _("Additional groups"),
				"Text" => _("Here you can enter a list of additional group memberships. The group names are separated by commas.")
			],
			'homeDirectory_upload' => [
				"Headline" => _("Home directory"), 'attr' => 'homeDirectory',
				"Text" => _("Please enter the path to the user's home directory.") . ' '
					. _('If you select an account profile, leave this field empty or enter the path defined by the profile.')
			],
			'homeDirectory' => [
				"Headline" => _("Home directory"), 'attr' => 'homeDirectory',
				"Text" => _("Please enter the path to the user's home directory.")
			],
			'deletehomedir' => [
				"Headline" => _("Home directory"),
				"Text" => _("Activating this checkbox will remove the user's home directory.")
			],
			'createhomedir' => [
				"Headline" => _("Home directory"),
				"Text" => _("This will create the user's home directory on the specified server.")
			],
			'deleteSudoers' => [
				"Headline" => _("Delete sudo rights"),
				"Text" => _("Deletes the user from all existing sudo rights.")
			],
			'uidCheckSuffix' => [
				"Headline" => _("Suffix for UID/user name check"),
				"Text" => _("LAM checks if the entered user name and UID are unique. Here you can enter the LDAP suffix that is used to search for duplicates. By default, the account type suffix is used. You only need to change this if you use multiple server profiles with different OUs but need unique user names or UIDs.")
			],
			'loginShells' => [
				"Headline" => _("Login shells"),
				"Text" => _("This is the list of valid login shells.")
			],
			'uidGenerator' => [
				"Headline" => _("UID generator"),
				"Text" => _("LAM will automatically suggest UID/GID numbers. You can either use a fixed range of numbers or an LDAP entry with object class \"sambaUnixIdPool\" or \"msSFU30DomainInfo\".")
					. ' ' . _('Magic number will set a fixed value that must match your server configuration.')
			],
			'sambaIDPoolDN' => [
				"Headline" => _("Samba ID pool DN"),
				"Text" => _("Please enter the DN of the LDAP entry with object class \"sambaUnixIdPool\".")
			],
			'windowsIDPoolDN' => [
				"Headline" => _("Windows domain info DN"),
				"Text" => _("Please enter the DN of the LDAP entry with object class \"msSFU30DomainInfo\".")
			],
			'magicNumber' => [
				"Headline" => _("Magic number"),
				"Text" => _("Please enter the magic number you configured on server side.")
			],
			'noObjectClass' => [
				"Headline" => _("Do not add object class"),
				"Text" => _("This will not add the posixAccount object class to the account.")
			],
			'excludeFromGroupSync' => [
				"Headline" => _('Exclude from group sync'),
				"Text" => _('Enter one group per line that should be ignored when syncing groups.')
			],
			'groupDn' => [
				"Headline" => _('Group DN'),
				"Text" => _('Enter the base DN of your groups here. This is only required if you want to display memberships on the self-service page.')
			],
			'userPassword' => [
				"Headline" => _("Password"), 'attr' => 'userPassword',
				"Text" => _("Please enter the password which you want to set for this account.")
			],
			'userPassword_lock' => [
				"Headline" => _("Lock password"),
				"Text" => _("If checked then the password will be deactivated by putting a \"!\" before the encrypted password.")
			],
			'useOldPwd' => [
				"Headline" => _('Password change with old password'),
				"Text" => _('Sends the old password together with the new password when the user sets a new password.')
			],
			'loginShell' => [
				"Headline" => _("Login shell"), 'attr' => 'loginShell',
				"Text" => _("To disable login use /bin/false.")
			],
			'addgroup' => [
				"Headline" => _("Additional groups"),
				"Text" => _("Hold the CTRL-key to (de)select multiple groups.") . ' ' . _("Can be left empty.")
			],
			'description' => [
				"Headline" => _("Description"), 'attr' => 'description',
				"Text" => _("Host description. If left empty host name will be used.")
			],
			'uidUser' => [
				"Headline" => _("User name"), 'attr' => 'uid',
				"Text" => _("User name of the user who should be created. Valid characters are: a-z,A-Z,0-9, @.-_. If user name is already used user name will be expanded with a number. The next free number will be used.")
			],
			'gecosUser' => [
				"Headline" => _("Gecos"), 'attr' => 'gecos',
				"Text" => _("User description.")
			],
			'gidNumberUser' => [
				"Headline" => _("Primary group"), 'attr' => 'gidNumber',
				"Text" => _("The primary group the user should be member of.")
			],
			'cnUser' => [
				"Headline" => _("Common name"), 'attr' => 'cn',
				"Text" => _("This is the natural name of the user. If empty, the first and last name or user name is used.")
			],
			'uidHost' => [
				"Headline" => _("Host name"), 'attr' => 'uid',
				"Text" => _("Host name of the host which should be created. Valid characters are: a-z,A-Z,0-9, .-_$. Host names are always ending with $. If last character is not $ it will be added. If host name is already used host name will be expanded with a number. The next free number will be used.")
			],
			'gecosHost' => [
				"Headline" => _("Gecos"), 'attr' => 'gecos',
				"Text" => _("Host description.")
			],
			'gidNumberHost' => [
				"Headline" => _("Primary group"), 'attr' => 'gidNumber',
				"Text" => _("The primary group the host should be member of.")
			],
			'cnHost' => [
				"Headline" => _("Common name"), 'attr' => 'cn',
				"Text" => _("This is the natural name of the host. If empty, the host name will be used.")
			]
		];

		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function init(string $base): void {
		// make optional if needed
		$modules = $_SESSION[$base]->get_type()->getModules();
		$this->autoAddObjectClasses = !$this->isOptional($modules) && !$this->skipObjectClass();
		// call parent init
		parent::init($base);
		$this->groups = [];
		$this->groups_orig = [];
		// list of all group names
		$groups = $this->findGroups($modules);
		if (count($groups) === 0) {
			StatusMessage("ERROR", _('No Unix groups found in LDAP! Please create one first.'));
			return;
		}
		$this->gonList = [];
		$this->gonList_orig = [];
	}

	/**
	 * {@inheritDoc}
	 */
	public function getManagedAttributes(string $typeId): array {
		$attrs = parent::getManagedAttributes($typeId);
		$typeManager = new TypeManager();
		if (!$typeManager->hasConfig()) {
			return $attrs;
		}
		$modules = $typeManager->getConfiguredType($typeId)->getModules();
		if ($this->manageCn($modules)) {
			$attrs[] = 'cn';
		}
		$attrs[] = $this->getHomedirAttrName($modules);
		$attrs[] = $this->getPasswordAttrName($modules);
		return $attrs;
	}

	/**
	 * {@inheritDoc}
	 */
	public function module_complete(): bool {
		if (!$this->skipObjectClass() && (!isset($this->attributes['objectClass']) || !in_array('posixAccount', $this->attributes['objectClass']))) {
			// no checks if object class is not set
			return true;
		}
		if (!isset($this->attributes['uid'][0]) || ($this->attributes['uid'][0] == '')) {
			return false;
		}
		if (!isset($this->attributes['uidNumber'][0]) || ($this->attributes['uidNumber'][0] == '')) {
			return false;
		}
		return (isset($this->attributes['gidNumber'][0]) && ($this->attributes['gidNumber'][0] != ''));
	}

	/**
	 * {@inheritDoc}
	 */
	public function load_attributes(array $attributes): void {
		parent::load_attributes($attributes);
		// get additional group memberships
		if (!isset($attributes['uid'][0])) {
			return;
		}
		$this->groups = $this->getUnixGroupMemberships($attributes['uid'][0]);
		$this->groups_orig = $this->groups;
		// get additional group of names memberships
		if (self::areGroupOfNamesActive()) {
			$this->gonList_orig = $this->getGoNMemberships($this->getAccountContainer()->dn_orig);
			$this->gonList = $this->gonList_orig;
		}
	}

	/**
	 * Returns the list of group names for the given user id.
	 *
	 * @param string $uid UID
	 * @return string[] group names
	 */
	private function getUnixGroupMemberships(string $uid): array {
		$typeSettings = $_SESSION['config']->get_typeSettings();
		$groups = [];
		$groupFilter = '(&(objectClass=posixGroup)(memberUid=' . $uid . '))';
		if (!empty($typeSettings['filter_group'])) {
			$typeFilter = $typeSettings['filter_group'];
			if (!str_starts_with($typeFilter, '(')) {
				$typeFilter = '(' . $typeFilter . ')';
			}
			$groupFilter = '(&' . $groupFilter . $typeFilter . ')';
		}
		$groupList = searchLDAPByFilter($groupFilter, ['cn'], ['group']);
		for ($i = 0; $i < count($groupList); $i++) {
			$groups[] = $groupList[$i]['cn'][0];
		}
		return $groups;
	}

	/**
	 * Returns the list of group of names for the given user id.
	 *
	 * @param string $dn DN
	 * @return string[] group of names
	 */
	private function getGoNMemberships(string $dn): array {
		$typeSettings = $_SESSION['config']->get_typeSettings();
		$userGoNs = [];
		$types = ['gon', 'group'];
		$gonList = [];
		foreach ($types as $type) {
			$gonFilter = '(|(&(objectClass=groupOfNames)(member=' . ldap_escape($dn, '', LDAP_ESCAPE_FILTER) . '))(&(objectClass=groupOfMembers)(member=' . ldap_escape($dn) . '))(&(objectClass=groupOfUniqueNames)(uniquemember=' . ldap_escape($dn) . ')))';
			if (!empty($typeSettings['filter_' . $type])) {
				$typeFilter = $typeSettings['filter_' . $type];
				if (!str_starts_with($typeFilter, '(')) {
					$typeFilter = '(' . $typeFilter . ')';
				}
				$gonFilter = '(&' . $gonFilter . $typeFilter . ')';
			}
			$gonListPart = searchLDAPByFilter($gonFilter, ['dn'], [$type]);
			$gonList = array_merge($gonList, $gonListPart);
		}
		for ($i = 0; $i < count($gonList); $i++) {
			$userGoNs[] = $gonList[$i]['dn'];
		}
		return array_values(array_unique($userGoNs));
	}

	/**
	 * {@inheritDoc}
	 */
	public function loadAttributesFromAccountCopy(array $ldapAttributes, array $attributesToIgnore = []): void {
		parent::loadAttributesFromAccountCopy($ldapAttributes, $attributesToIgnore);
		if (!empty($ldapAttributes['uid'][0])) {
			$this->groups = $this->getUnixGroupMemberships($ldapAttributes['uid'][0]);
		}
		if (self::areGroupOfNamesActive()) {
			$this->gonList = $this->getGoNMemberships($ldapAttributes['dn']);
		}
	}

	/**
	 * {@inheritDoc}
	 */
	public function save_attributes(): array {
		if (!$this->skipObjectClass() && (!in_array('posixAccount', $this->attributes['objectClass']) && !in_array('posixAccount', $this->orig['objectClass']))) {
			// skip saving if the extension was not added/modified
			return [];
		}
		if ($this->allowsToCreateGroupWithSameName() && isset($this->attributes['gidNumber'][0]) && ($this->attributes['gidNumber'][0] === self::CREATE_GROUP_WITH_SAME_NAME)) {
			$newGroupName = $this->attributes['uid'][0];
			$existingGid = $this->getGID($newGroupName);
			if ($existingGid !== null) {
				$this->attributes['gidNumber'][0] = $existingGid;
			}
			else {
				$groupType = $this->getPosixGroupType();
				$sessionKey = 'TMP' . generateRandomText();
				$accountContainerTmp = new accountContainer($groupType, $sessionKey);
				$_SESSION[$sessionKey] = &$accountContainerTmp;
				$accountContainerTmp->new_account();
				$isRfc2307bis = false;
				$posixGroupModule = $accountContainerTmp->getAccountModule('posixGroup');
				$posixGroupRfc2307bisModule = $accountContainerTmp->getAccountModule('rfc2307bisPosixGroup');
				if (($posixGroupModule === null) && ($posixGroupRfc2307bisModule !== null)) {
					$posixGroupModule = $posixGroupRfc2307bisModule;
					$isRfc2307bis = true;
				}
				$errors = [];
				$nextGid = $posixGroupModule->getNextGIDs(1, $errors, $groupType);
				unset($_SESSION[$sessionKey]);
				if ($nextGid !== null) {
					$dnNewGroup = 'cn=' . $newGroupName . ',' . $groupType->getSuffix();
					if ($isRfc2307bis) {
						$attributesNewGroup = [
							'cn' => [$newGroupName],
							'gidNumber' => $nextGid[0],
							'objectClass' => ['namedObject', 'posixGroup'],
						];
					}
					else {
						$attributesNewGroup = [
							'cn' => [$newGroupName],
							'gidNumber' => [(string) $nextGid[0]],
							'objectClass' => ['posixGroup'],
						];
					}
					$newGroupSuccess = ldapAddNewEntry(getLDAPServerHandle(), $dnNewGroup, $attributesNewGroup);
					if ($newGroupSuccess) {
						logNewMessage(LOG_NOTICE, 'Created new group: ' . $newGroupName);
						$this->attributes['gidNumber'][0] = (string) $nextGid[0];
						$this->groupCache = null;
					}
					else {
						logNewMessage(LOG_ERR, 'Unable to create new group: ' . getDefaultLDAPErrorString(getLDAPServerHandle()));
					}
				}
			}
		}
		$modules = $this->getAccountContainer()->get_type()->getModules();
		// get default changes
		$return = parent::save_attributes();
		// add information about clear text password and password status change
		$return[$this->getAccountContainer()->dn_orig]['info']['userPasswordClearText'][0] = $this->clearTextPassword;
		$pwdAttrName = $this->getPasswordAttrName($modules);
		if (isset($this->orig[$pwdAttrName][0]) && isset($this->attributes[$pwdAttrName][0])) {
			if ((pwd_is_enabled($this->orig[$pwdAttrName][0]) && pwd_is_enabled($this->attributes[$pwdAttrName][0]))
				|| (!pwd_is_enabled($this->orig[$pwdAttrName][0]) && !pwd_is_enabled($this->attributes[$pwdAttrName][0]))) {
				$return[$this->getAccountContainer()->dn_orig]['info']['userPasswordStatusChange'][0] = 'unchanged';
			}
			elseif (pwd_is_enabled($this->orig[$pwdAttrName][0])) {
				$return[$this->getAccountContainer()->dn_orig]['info']['userPasswordStatusChange'][0] = 'locked';
			}
			else {
				$return[$this->getAccountContainer()->dn_orig]['info']['userPasswordStatusChange'][0] = 'unlocked';
			}
		}
		if ($this->skipObjectClass() || in_array('posixAccount', $this->attributes['objectClass'])) {
			// Remove primary group from additional groups
			if (!isset($this->moduleSettings['posixAccount_primaryGroupAsSecondary'][0])
				|| ($this->moduleSettings['posixAccount_primaryGroupAsSecondary'][0] != 'true')) {
				for ($i = 0; $i < count($this->groups); $i++) {
					if ($this->groups[$i] == $this->getGroupName($this->attributes['gidNumber'][0])) {
						unset($this->groups[$i]);
					}
				}
			}
			else {
				// add user as memberuid in primary group
				$primaryGroupName = $this->getGroupName($this->attributes['gidNumber'][0]);
				if (!in_array($primaryGroupName, $this->groups)) {
					$this->groups[] = $primaryGroupName;
				}
				// add user as member in group of names if auto-sync is activated
				if ($this->isBooleanConfigOptionSet('posixGroup_autoSyncGon')) {
					$allGons = $this->findGroupOfNames();
					foreach ($allGons as $gonDn => $gonData) {
						if (in_array_ignore_case('posixGroup', $gonData['objectclass'])) {
							$gonCn = $gonData['cn'][0];
							if (($gonCn === $primaryGroupName) && !in_array($gonDn, $this->gonList)) {
								$this->gonList[] = $gonDn;
							}
						}
					}
				}
			}

			// Set additional group memberships
			if (isset($this->orig['uid'][0]) && ($this->orig['uid'][0] != '') && ($this->attributes['uid'][0] != $this->orig['uid'][0])) {
				// find affected groups
				$groupList = searchLDAPByAttribute('memberUid', $this->orig['uid'][0], 'posixGroup', ['dn'], ['group']);
				for ($i = 0; $i < count($groupList); $i++) {
					// replace old user name with new one
					$return[$groupList[$i]['dn']]['remove']['memberUid'][] = $this->orig['uid'][0];
					$return[$groupList[$i]['dn']]['add']['memberUid'][] = $this->attributes['uid'][0];
				}
			}
			else {
				// update groups.
				$add = array_delete($this->groups_orig, $this->groups);
				$remove = array_delete($this->groups, $this->groups_orig);
				$groupList = searchLDAPByAttribute('cn', '*', 'posixGroup', ['cn', 'dn'], ['group']);
				$cn2dn = [];
				for ($i = 0; $i < count($groupList); $i++) {
					$cn2dn[$groupList[$i]['cn'][0]] = $groupList[$i]['dn'];
				}
				for ($i = 0; $i < count($add); $i++) {
					if (isset($cn2dn[$add[$i]])) {
						$return[$cn2dn[$add[$i]]]['add']['memberUid'][] = $this->attributes['uid'][0];
					}
				}
				for ($i = 0; $i < count($remove); $i++) {
					if (isset($cn2dn[$remove[$i]])) {
						$return[$cn2dn[$remove[$i]]]['remove']['memberUid'][] = $this->attributes['uid'][0];
					}
				}
			}
		}
		elseif (in_array('posixAccount', $this->orig['objectClass']) && !empty($this->orig['uid'][0])) {
			// Unix extension was removed, clean group memberships
			$groupList = searchLDAPByAttribute('memberUid', $this->orig['uid'][0], 'posixGroup', ['dn'], ['group']);
			for ($i = 0; $i < count($groupList); $i++) {
				// remove user name
				$return[$groupList[$i]['dn']]['remove']['memberUid'][] = $this->orig['uid'][0];
			}
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function postModifyActions(bool $newAccount, array $attributes): array {
		$messages = [];
		$accountContainer = $this->getAccountContainer();
		if (($accountContainer == null) || empty($accountContainer->finalDN)) {
			return $messages;
		}
		$modules = $accountContainer->get_type()->getModules();
		// set exop password
		$messages = array_merge($messages, $this->setExopPassword($this->moduleSettings));
		// create home directories if needed
		$homeDirAttr = $this->getHomedirAttrName($modules);
		$lamdaemonServerList = $_SESSION['config']->getConfiguredScriptServers();
		if (count($this->lamdaemonServers) > 0) {
			foreach ($lamdaemonServerList as $lamdaemonServer) {
				if (!in_array($lamdaemonServer->getServer(), $this->lamdaemonServers)) {
					continue;
				}
				$remote = new Remote();
				try {
					$remote->connect($lamdaemonServer);
				}
				catch (LAMException $e) {
					$messages[] = ['ERROR', $e->getTitle(), $e->getMessage()];
					continue;
				}
				$result = self::createHomeDirectory($remote, $lamdaemonServer, $this->attributes['uid'][0],
					$this->attributes[$homeDirAttr][0], $this->attributes['uidNumber'][0],
					$this->attributes['gidNumber'][0], $_SESSION['config']->get_scriptRights());
				$remote->disconnect();
				// lamdaemon results
				if (!empty($result)) {
					$singleresult = explode(",", $result);
					$messages[] = in_array($singleresult[0], ['ERROR', 'INFO', 'WARN'], true) ? $singleresult : ['ERROR', $result];
				}
			}
		}
		// move home directory if needed
		if (!empty($this->orig[$homeDirAttr][0]) && !empty($this->attributes[$homeDirAttr][0])
			&& ($this->orig[$homeDirAttr][0] != $this->attributes[$homeDirAttr][0])) {
			foreach ($lamdaemonServerList as $lamdaemonServer) {
				$remote = new Remote();
				try {
					$remote->connect($lamdaemonServer);
				}
				catch (LAMException $e) {
					$messages[] = ['ERROR', $e->getTitle(), $e->getMessage()];
					continue;
				}
				$result = $remote->execute(
					implode(
						self::$SPLIT_DELIMITER,
						[
							$this->attributes['uid'][0],
							"home",
							"move",
							$lamdaemonServer->getHomeDirPrefix() . $this->orig[$homeDirAttr][0],
							$this->attributes['uidNumber'][0],
							$lamdaemonServer->getHomeDirPrefix() . $this->attributes[$homeDirAttr][0]]
					));
				$remote->disconnect();
				// lamdaemon results
				if (!empty($result)) {
					$singleresult = explode(",", $result);
					if (in_array($singleresult[0], ['ERROR', 'INFO', 'WARN'], true)) {
						$messages[] = $singleresult;
					}
				}
			}
		}
		// set new group on homedirectory
		if (!empty($this->orig[$homeDirAttr][0]) && !empty($this->attributes[$homeDirAttr][0])
			&& ($this->orig['gidNumber'][0] != $this->attributes['gidNumber'][0])) {
			foreach ($lamdaemonServerList as $lamdaemonServer) {
				$remote = new Remote();
				try {
					$remote->connect($lamdaemonServer);
				}
				catch (LAMException $e) {
					$messages[] = ['ERROR', $e->getTitle(), $e->getMessage()];
					continue;
				}
				$result = $remote->execute(
					implode(
						self::$SPLIT_DELIMITER,
						[
							$this->attributes['uid'][0],
							"home",
							"chgrp",
							$lamdaemonServer->getHomeDirPrefix() . $this->attributes[$homeDirAttr][0],
							$this->attributes['uidNumber'][0],
							$this->attributes['gidNumber'][0]]
					));
				$remote->disconnect();
				// lamdaemon results
				if (!empty($result)) {
					$singleresult = explode(",", $result);
					if (in_array($singleresult[0], ['ERROR', 'INFO', 'WARN'], true)) {
						$messages[] = $singleresult;
					}
				}
			}
		}
		// set group of names
		if (self::areGroupOfNamesActive()) {
			$gons = $this->findGroupOfNames();
			$toAdd = array_values(array_diff($this->gonList, $this->gonList_orig));
			$toRem = array_values(array_diff($this->gonList_orig, $this->gonList));
			// update groups if DN changed
			if (isset($accountContainer->dn_orig) && (strtolower($accountContainer->dn_orig) !== strtolower($accountContainer->finalDN))) {
				// update owner/member/uniqueMember attributes
				$searchAttrs = ['member', 'uniquemember', 'owner'];
				foreach ($searchAttrs as $searchAttr) {
					$ownerGroups = searchLDAPByAttribute($searchAttr, $accountContainer->dn_orig, null, ['dn', $searchAttr], ['gon', 'group']);
					for ($i = 0; $i < count($ownerGroups); $i++) {
						$found = false;
						$newOwners = $ownerGroups[$i][$searchAttr];
						for ($o = 0; $o < count($newOwners); $o++) {
							if ($newOwners[$o] == $accountContainer->dn_orig) {
								$newOwners[$o] = $accountContainer->finalDN;
								$found = true;
								break;
							}
						}
						if ($found) {
							$attributesToModify = [$searchAttr => $newOwners];
							$success = ldapModifyAttributes($_SESSION['ldap']->server(), $ownerGroups[$i]['dn'], $attributesToModify);
							if (!$success) {
								$ldapError = getDefaultLDAPErrorString($_SESSION['ldap']->server());
								logNewMessage(LOG_ERR, 'Unable to modify attributes of DN: ' . $ownerGroups[$i]['dn'] . ' (' . $ldapError . ').');
								logNewMessage(LOG_DEBUG, print_r($attributesToModify, true));
								$messages[] = ['ERROR', sprintf(_('Was unable to modify attributes of DN: %s.'), $ownerGroups[$i]['dn']), $ldapError];
							}
						}
					}
				}
			}
			// add groups
			for ($i = 0; $i < count($toAdd); $i++) {
				if (isset($gons[$toAdd[$i]])) {
					$attrName = 'member';
					if (in_array_ignore_case('groupOfUniqueNames', $gons[$toAdd[$i]]['objectclass'])) {
						$attrName = 'uniquemember';
					}
					$success = ldapAddAttributes($_SESSION['ldap']->server(), $toAdd[$i], [$attrName => [$accountContainer->finalDN]]);
					if (!$success) {
						logNewMessage(LOG_ERR, 'Unable to add user ' . $accountContainer->finalDN . ' to group: ' . $toAdd[$i] . ' (' . ldap_error($_SESSION['ldap']->server()) . ').');
						$messages[] = ['ERROR', sprintf(_('Was unable to add attributes to DN: %s.'), $toAdd[$i]), getDefaultLDAPErrorString($_SESSION['ldap']->server())];
					}
					else {
						logNewMessage(LOG_NOTICE, 'Added user ' . $accountContainer->finalDN . ' to group: ' . $toAdd[$i]);
					}
				}
			}
			// remove groups
			for ($i = 0; $i < count($toRem); $i++) {
				if (isset($gons[$toRem[$i]])) {
					$attrName = 'member';
					if (in_array_ignore_case('groupOfUniqueNames', $gons[$toRem[$i]]['objectclass'])) {
						$attrName = 'uniquemember';
					}
					$success = ldapDeleteAttributes($_SESSION['ldap']->server(), $toRem[$i], [$attrName => [$accountContainer->dn_orig]]);
					if (!$success) {
						logNewMessage(LOG_ERR, 'Unable to delete user ' . $accountContainer->finalDN . ' from group: ' . $toRem[$i] . ' (' . ldap_error($_SESSION['ldap']->server()) . ').');
						$messages[] = ['ERROR', sprintf(_('Was unable to remove attributes from DN: %s.'), $toRem[$i]), getDefaultLDAPErrorString($_SESSION['ldap']->server())];
					}
					else {
						logNewMessage(LOG_NOTICE, 'Removed user ' . $accountContainer->finalDN . ' from group: ' . $toRem[$i]);
					}
				}
			}
		}
		return $messages;
	}

	/**
	 * Creates a user home directory.
	 *
	 * @param Remote $remote remote connection
	 * @param RemoteServerConfiguration $config remote configuration
	 * @param string $userName user name
	 * @param string $path home directory path
	 * @param string $uidNumber uid number
	 * @param string $gidNumber gid number
	 * @param string $rights rights (e.g. 750)
	 * @return string output
	 */
	public static function createHomeDirectory(Remote $remote, RemoteServerConfiguration $config, string $userName,
											   string $path, string $uidNumber, string $gidNumber, string $rights) {
		if ($rights === '') {
			$rights = '750';
		}
		if (!str_starts_with($rights, '0')) {
			$rights = '0' . $rights;
		}
		return $remote->execute(
			implode(
				self::$SPLIT_DELIMITER,
				[
					$userName,
					"home",
					"add",
					$config->getHomeDirPrefix() . $path,
					$rights,
					$uidNumber,
					$gidNumber]
			));
	}

	/**
	 * Sets the password via ldap_exop if configured.
	 *
	 * @param array<string, string[]> $settings settings
	 * @return array<string|string[]>[] error message parameters if any
	 */
	private function setExopPassword($settings): array {
		if (!empty($this->clearTextPassword) && !empty($settings['posixAccount_pwdHash'][0])
			&& ($settings['posixAccount_pwdHash'][0] === 'LDAP_EXOP')) {
			$success = ldapChangePasswordExop($_SESSION['ldap']->server(), $this->getAccountContainer()->finalDN, $this->clearTextPassword);
			if (!$success) {
				return [['ERROR', _('Unable to set password'), getExtendedLDAPErrorMessage($_SESSION['ldap']->server())]];
			}
			if (strtolower($_SESSION['ldap']->getUserName()) === strtolower($this->getAccountContainer()->finalDN)) {
				$_SESSION['ldap']->tryAndApplyNewPassword($this->clearTextPassword);
			}
		}
		return [];
	}

	/**
	 * {@inheritDoc}
	 */
	public function delete_attributes(): array {
		$return = [];
		// remove memberUids if set
		$groups = searchLDAPByAttribute('memberUid', $this->attributes['uid'][0], 'posixGroup', ['dn'], ['group']);
		for ($i = 0; $i < count($groups); $i++) {
			$return[$groups[$i]['dn']]['remove']['memberUid'][] = $this->attributes['uid'][0];
		}
		// stop here if referential integrity overlay is active
		$config = $this->getAccountContainer()->get_type()->getTypeManager()->getConfig();
		if ($config->isReferentialIntegrityOverlayActive()) {
			return $return;
		}
		// remove from group of names
		$dn = $this->getAccountContainer()->dn_orig;
		$filter = '(&(|(member=' . $dn . ')(uniquemember=' . $dn . '))(|(objectClass=groupOfNames)(objectClass=groupOfUniqueNames)(objectClass=groupOfMembers)))';
		$gons = searchLDAPByFilter($filter, ['member', 'uniquemember'], ['group', 'gon']);
		for ($i = 0; $i < count($gons); $i++) {
			if (isset($gons[$i]['member'])) {
				$return[$gons[$i]['dn']]['remove']['member'][] = $dn;
			}
			elseif (isset($gons[$i]['uniquemember'])) {
				$return[$gons[$i]['dn']]['remove']['uniquemember'][] = $dn;
			}
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function preDeleteActions(): array {
		$return = [];
		// delete home directory
		if (isset($_POST['deletehomedir']) && ($_POST['deletehomedir'] == 'on')) {
			$modules = $this->getAccountContainer()->get_type()->getModules();
			$homeDirAttr = $this->getHomedirAttrName($modules);
			// get list of lamdaemon servers
			$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
			// try to delete directory on all servers
			foreach ($lamdaemonServers as $lamdaemonServer) {
				$remote = new Remote();
				try {
					$remote->connect($lamdaemonServer);
					$result = $remote->execute(
						implode(
							self::$SPLIT_DELIMITER,
							[
								$this->attributes['uid'][0],
								"home",
								"rem",
								$lamdaemonServer->getHomeDirPrefix() . $this->attributes[$homeDirAttr][0],
								$this->attributes['uidNumber'][0]
							]
						));
					$remote->disconnect();
				}
				catch (LAMException $e) {
					$return[] = ['ERROR', $e->getTitle(), $e->getMessage()];
				}
				// lamdaemon results
				if (!empty($result)) {
					$singleresult = explode(",", $result);
					if (in_array($singleresult[0], ['ERROR', 'WARN', 'INFO'], true)) {
						$return[] = $singleresult;
					}
				}
			}
		}
		// delete sudo rights
		if (isset($_POST['deleteSudoers']) && ($_POST['deleteSudoers'] == 'on')) {
			$result = searchLDAPByAttribute('sudoUser', $this->attributes['uid'][0], 'sudoRole', ['dn'], ['sudo']);
			foreach ($result as $attrs) {
				$dn = $attrs['dn'];
				$success = ldapDeleteAttributes($_SESSION['ldap']->server(), $dn, ['sudoUser' => [$this->attributes['uid'][0]]]);
				if (!$success) {
					$return[] = ['ERROR', getDefaultLDAPErrorString($_SESSION['ldap']->server())];
				}
			}
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function process_attributes(): array {
		$this->getAccountContainer()->replaceWildcardsInPOST($this->getWildcardTargetAttributeNames());
		$modules = $this->getAccountContainer()->get_type()->getModules();
		$typeId = $this->getAccountContainer()->get_type()->getId();
		$errors = [];
		if (isset($_POST['addObjectClass'])) {
			$this->attributes['objectClass'] ??= [];
			if (!in_array('posixAccount', $this->attributes['objectClass'])) {
				$this->attributes['objectClass'][] = 'posixAccount';
			}
			return $errors;
		}
		if (isset($_POST['remObjectClass'])) {
			$this->attributes['objectClass'] = array_delete(['posixAccount'], $this->attributes['objectClass']);
			$attrs = $this->getManagedAttributes($this->getAccountContainer()->get_type()->getId());
			foreach ($attrs as $name) {
				if (isset($this->attributes[$name])) {
					unset($this->attributes[$name]);
				}
			}
			return $errors;
		}
		// skip processing if object class is not set
		if ($this->isOptional($modules) && !$this->skipObjectClass() && (!isset($this->attributes['objectClass']) || !in_array('posixAccount', $this->attributes['objectClass']))) {
			return $errors;
		}
		$groups = $this->findGroups($modules); // list of all group names
		if (count($groups) === 0) {
			// abort if no groups were found
			return [];
		}
		if (isset($_POST['loginShell'])) {
			$this->attributes['loginShell'][0] = $_POST['loginShell'];
		}
		if (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos') && isset($_POST['gecos'])) {
			$this->attributes['gecos'][0] = $_POST['gecos'];
		}
		if (isset($this->orig['uid'][0]) && ($this->orig['uid'][0] != '') && (trim($_POST['uid']) != $this->attributes['uid'][0])) {
			$errors[] = $this->messages['uid'][0];
		}
		if (isset($this->orig['gidNumber'][0]) && ($this->orig['gidNumber'][0] != '') && ($_POST['gidNumber'] != $this->attributes['gidNumber'][0])) {
			$errorMessage = $this->messages['gidNumber'][2];
			$errorMessage[] = [$this->orig['gidNumber'][0], $this->orig['uidNumber'][0], $_POST['gidNumber']];
			$errors[] = $errorMessage;
			if ($this->isBooleanConfigOptionSet('posixAccount_primaryGroupAsSecondary') && !empty($this->attributes['gidNumber'][0])) {
				// change primary group in $this->groups
				$oldGroupName = $this->getGroupName($this->attributes['gidNumber'][0]);
				$newGroupName = $this->getGroupName($_POST['gidNumber']);
				if (!empty($oldGroupName) && !empty($newGroupName)) {
					$this->groups = array_delete([$oldGroupName], $this->groups);
					$this->groups[] = $newGroupName;
					// sync group of names if needed
					if ($this->isBooleanConfigOptionSet('posixGroup_autoSyncGon')) {
						$allGons = $this->findGroupOfNames();
						foreach ($allGons as $gonDn => $gonData) {
							if (in_array_ignore_case('posixGroup', $gonData['objectclass'])) {
								$gonCn = $gonData['cn'][0];
								if (($gonCn === $newGroupName) && !in_array($gonDn, $this->gonList)) {
									$this->gonList[] = $gonDn;
								}
								if (($gonCn === $oldGroupName) && in_array($gonDn, $this->gonList)) {
									$this->gonList = array_delete([$gonDn], $this->gonList);
								}
							}
						}
					}
				}
			}
		}
		if (isset($this->orig['uidNumber'][0]) && $this->orig['uidNumber'][0] != '' && trim($_POST['uidNumber']) != $this->attributes['uidNumber'][0]) {
			$errorMessage = $this->messages['uidNumber'][5];
			$errorMessage[] = [$this->orig['uidNumber'][0], $_POST['uidNumber']];
			$errors[] = $errorMessage;
		}
		$homedirAttrName = $this->getHomedirAttrName($modules);
		if (isset($_POST['homeDirectory']) && isset($this->orig[$homedirAttrName][0]) && ($this->orig[$homedirAttrName][0] != '') && ($_POST['homeDirectory'] != $this->attributes[$homedirAttrName][0])) {
			$errorMessage = $this->messages['homeDirectory'][3];
			$errorMessage[] = [$this->orig[$homedirAttrName][0], $_POST['homeDirectory']];
			$errors[] = $errorMessage;
		}
		// get list of DNS names or IPs
		$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
		$this->lamdaemonServers = [];
		for ($h = 0; $h < count($lamdaemonServers); $h++) {
			if (isset($_POST['createhomedir_' . $h]) && ($_POST['createhomedir_' . $h] === 'on')) {
				$this->lamdaemonServers[] = $lamdaemonServers[$h]->getServer();
			}
		}
		if (isset($_POST['homeDirectory'])) {
			$this->attributes[$homedirAttrName][0] = $_POST['homeDirectory'];
		}
		// Load attributes
		if ($this->isPasswordManaged()) {
			if (isset($_POST['lockPassword'])) {
				$this->lock($modules);
			}
			if (isset($_POST['unlockPassword'])) {
				$this->unlock($modules);
			}
			if (isset($_POST['removePassword'])) {
				unset($this->attributes[$this->getPasswordAttrName($modules)]);
			}
		}
		if ($this->manageCn($modules)) {
			$this->processMultiValueInputTextField('cn', $errors, 'cn');
		}
		$this->attributes['uidNumber'][0] = trim($_POST['uidNumber']);
		$this->attributes['gidNumber'][0] = $_POST['gidNumber'];
		if ($this->get_scope() == 'user') {
			if (($this->attributes['uid'][0] != $_POST['uid']) && !get_preg($_POST['uid'], '!upper')) {
				$errors[] = $this->messages['uid'][1];
			}
			if (!get_preg($this->attributes[$homedirAttrName][0], 'homeDirectory')) {
				$errors[] = $this->messages['homeDirectory'][0];
			}
		}
		$this->attributes['uid'][0] = trim($_POST['uid']);
		// Check if UID is valid. If none value was entered, the next usable value will be inserted
		// load min and may uidNumber
		if ($this->get_scope() == 'user') {
			$minID = intval($this->moduleSettings['posixAccount_' . $typeId . '_minUID'][0]);
			$maxID = intval($this->moduleSettings['posixAccount_' . $typeId . '_maxUID'][0]);
		}
		else {
			$minID = intval($this->moduleSettings['posixAccount_' . $typeId . '_minMachine'][0]);
			$maxID = intval($this->moduleSettings['posixAccount_' . $typeId . '_maxMachine'][0]);
		}
		$uids = $this->getUIDs($typeId);
		if ($this->attributes['uidNumber'][0] === '') {
			// No id-number given
			if (!isset($this->orig['uidNumber'][0]) || ($this->orig['uidNumber'][0] == '')) {
				// new account -> we have to find a free id-number
				$newUID = $this->getNextUIDs(1, $errors, $typeId);
				if (is_array($newUID)) {
					$this->attributes['uidNumber'][0] = $newUID[0];
				}
				else {
					$errors[] = $this->messages['uidNumber'][3];
				}
			}
			else {
				$this->attributes['uidNumber'][0] = $this->orig['uidNumber'][0];
			}
			// old account -> return id-number which has been used
		}
		elseif ($this->getAccountContainer()->isNewAccount || !isset($this->orig['uidNumber'][0]) || ($this->orig['uidNumber'][0] != $this->attributes['uidNumber'][0])) {
			// check manual ID
			// check range
			if (($this->get_scope() === 'user')
				&& (!isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers']) || ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] === 'range'))
				&& (!is_numeric($this->attributes['uidNumber'][0]) || ($this->attributes['uidNumber'][0] < $minID) || ($this->attributes['uidNumber'][0] > $maxID))) {
				$errors[] = ['ERROR', _('ID-Number'), sprintf(_('Please enter a value between %s and %s!'), $minID, $maxID)];
			}
			if (($this->get_scope() === 'host')
				&& (!isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts']) || ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'range'))
				&& (!is_numeric($this->attributes['uidNumber'][0]) || ($this->attributes['uidNumber'][0] < $minID) || ($this->attributes['uidNumber'][0] > $maxID))) {
				$errors[] = ['ERROR', _('ID-Number'), sprintf(_('Please enter a value between %s and %s!'), $minID, $maxID)];
			}
			// id-number is in use and account is a new account
			if ((in_array($this->attributes['uidNumber'][0], $uids)) && !isset($this->orig['uidNumber'][0])) {
				$errors[] = $this->messages['uidNumber'][3];
			}
			// id-number is in use, account is existing account and id-number is not used by itself
			if ((in_array($this->attributes['uidNumber'][0], $uids))
				&& isset($this->orig['uidNumber'][0])
				&& ($this->orig['uidNumber'][0] != $this->attributes['uidNumber'][0])) {
				$errors[] = $this->messages['uidNumber'][3];
				$this->attributes['uidNumber'][0] = $this->orig['uidNumber'][0];
			}
		}
		// Create automatic useraccount with number if original user already exists
		// Reset name to original name if new name is in use
		// Set username back to original name if new username is in use
		if ($this->userNameExists($this->attributes['uid'][0], $typeId) && isset($this->orig['uid'][0]) && ($this->orig['uid'][0] != '')) {
			$this->attributes['uid'][0] = $this->orig['uid'][0];
		}
		else {
			// Change uid to a new uid until a free uid is found
			while ($this->userNameExists($this->attributes['uid'][0], $typeId)) {
				$this->attributes['uid'][0] = $this->getNextUserName($this->attributes['uid'][0], array_keys($this->getAccountContainer()->getAccountModules()));
			}
		}
		// Show warning if LAM has changed username
		if ($this->attributes['uid'][0] != trim($_POST['uid'])) {
			$userNames = $this->getUserNames($typeId);
			if ($this->get_scope() == 'user') {
				$error = $this->messages['uid'][5];
				$error[] = [htmlspecialchars($userNames[trim($_POST['uid'])])];
				$errors[] = $error;
			}
			if ($this->get_scope() == 'host') {
				$error = $this->messages['uid'][6];
				$error[] = [htmlspecialchars($userNames[trim($_POST['uid'])])];
				$errors[] = $error;
			}
		}
		if (($this->get_scope() == 'user') && !get_preg($this->attributes['uid'][0], 'username')) {
			// Check if Username contains only valid characters
			$errors[] = $this->messages['uid'][2];
		}
		if ($this->get_scope() == 'host') {
			// Check if Hostname contains only valid characters
			if (!get_preg($this->attributes['uid'][0], 'hostname')) {
				$errors[] = $this->messages['uid'][4];
			}
			$this->attributes[$homedirAttrName][0] ??= '/dev/null';
			$this->attributes['loginShell'][0] ??= '/bin/false';
		}
		$attributeList = [$homedirAttrName];
		if (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos')) {
			$attributeList[] = 'gecos';
		}
		for ($i = 0; $i < count($attributeList); $i++) {
			if (isset($this->attributes[$attributeList[$i]][0])) {
				$value = $this->attributes[$attributeList[$i]][0];
				$replacedValue = $this->checkASCII($value);
				if ($value != $replacedValue) {
					$this->attributes[$attributeList[$i]][0] = $replacedValue;
					$errors[] = ['WARN', $attributeList[$i], _('Changed value because only ASCII characters are allowed.')];
				}
			}
		}
		if ($this->get_scope() == 'user') {
			// set SASL password for new and renamed users
			if (!empty($this->attributes['uid'][0]) && !empty($this->moduleSettings['posixAccount_pwdHash'][0])
				&& ($this->moduleSettings['posixAccount_pwdHash'][0] === 'SASL')) {
				$this->attributes[$this->getPasswordAttrName($modules)][0] = '{SASL}' . $this->attributes['uid'][0];
			}
			// set K5KEY password for new users
			if (!empty($this->moduleSettings['posixAccount_pwdHash'][0]) && ($this->moduleSettings['posixAccount_pwdHash'][0] === 'K5KEY')) {
				$this->attributes[$this->getPasswordAttrName($modules)][0] = pwd_hash('x', true, $this->moduleSettings['posixAccount_pwdHash'][0]);
			}
		}
		// Return error-messages
		return $errors;
	}

	/**
	 * Returns if groups with same name can be created.
	 *
	 * @param ?string $typeId type ID
	 * @return bool creation is possible
	 */
	private function allowsToCreateGroupWithSameName(?string $typeId = null): bool {
		$typeId ??= $this->getAccountContainer()->get_type()->getId();
		if (($this->get_scope() !== 'user')
			|| $this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hideCreateGroup')) {
			return false;
		}
		$groupType = $this->getPosixGroupType();
		return ($groupType !== null);
	}

	/**
	 * Returns the first found group type that contains posixGroup.
	 *
	 * @return ConfiguredType|null type
	 */
	private function getPosixGroupType() {
		$typeManager = new TypeManager();
		$groupTypes = $typeManager->getConfiguredTypesForScope('group');
		foreach ($groupTypes as $groupType) {
			$modules = $groupType->getModules();
			if (in_array('posixGroup', $modules)) {
				return $groupType;
			}
			if (in_array('rfc2307bisPosixGroup', $modules)) {
				return $groupType;
			}
		}
		return null;
	}

	/**
	 * Checks if an attribute contains only ASCII characters and replaces invalid characters.
	 *
	 * @param string $attribute attribute value
	 * @return string attribute value with replaced non-ASCII characters
	 */
	private function checkASCII(string $attribute): string {
		if ($attribute === '') {
			return '';
		}
		// replace special characters
		$attribute = str_replace(array_keys($this->umlautReplacements), array_values($this->umlautReplacements), $attribute);
		// remove remaining UTF-8 characters
		for ($c = 0; $c < strlen($attribute); $c++) {
			if (ord($attribute[$c]) > 127) {
				$attribute = str_replace($attribute[$c], "", $attribute);
				$c--;
			}
		}
		return $attribute;
	}

	/**
	 * Processes user input of the group selection page.
	 * It checks if all input values are correct and updates the associated LDAP attributes.
	 *
	 * @return array<string|string[]>[] list of info/error messages
	 */
	public function process_group(): array {
		$typeId = $this->getAccountContainer()->get_type()->getId();
		// Unix groups
		if ($this->isBooleanConfigOptionSet('posixGroup_autoSyncGon')) {
			$this->syncGonToGroups();
		}
		elseif (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hideposixGroups')) {
			if (isset($_POST['groups_2']) && isset($_POST['groups_left'])) { // Add groups to list
				// add new group
				$this->groups = @array_merge($this->groups, $_POST['groups_2']);
			}
			elseif (isset($_POST['groups_1']) && isset($_POST['groups_right'])) { // remove groups from list
				$this->groups = array_delete($_POST['groups_1'], $this->groups);
			}
		}
		// group of names
		if (self::areGroupOfNamesActive() && !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegon')) {
			if (isset($_POST['gon_2']) && isset($_POST['gon_left'])) { // Add groups to list
				// add new group
				$this->gonList = @array_merge($this->gonList, $_POST['gon_2']);
			}
			elseif (isset($_POST['gon_1']) && isset($_POST['gon_right'])) { // remove groups from list
				$this->gonList = array_delete($_POST['gon_1'], $this->gonList);
			}
		}
		// sync Unix to GoN
		if (isset($_POST['form_subpage_posixAccount_group_syncU2GON'])) {
			$this->manualSyncUnixToGon($typeId);
		}
		// sync GoN to Unix
		if (isset($_POST['form_subpage_posixAccount_group_syncGON2U'])) {
			$this->manualSyncGonToUnix($this->getAccountContainer()->get_type());
		}
		// sync Windows to Unix
		if (isset($_POST['form_subpage_posixAccount_group_syncWin2U'])) {
			$this->manualSyncWindowsToUnix($this->getAccountContainer()->get_type());
		}
		return [];
	}

	/**
	 * Syncs the Unix groups to group of names.
	 *
	 * @param string $typeId type ID
	 */
	private function manualSyncUnixToGon($typeId): void {
		$allGons = $this->findGroupOfNames();
		$namesToIgnore = [];
		if (!empty($this->moduleSettings['posixAccount_' . $typeId . '_syncGroupsExclusions'])) {
			$namesToIgnore = $this->moduleSettings['posixAccount_' . $typeId . '_syncGroupsExclusions'];
			$namesToIgnore = array_map(trim(...), $namesToIgnore);
		}
		// remove all groups that are not in Unix
		if (isset($_POST['syncDeleteGroups']) && ($_POST['syncDeleteGroups'] == 'on')) {
			$toDelete = [];
			foreach ($this->gonList as $currentGon) {
				$gonName = $this->getGonName($currentGon, $allGons);
				if (in_array($gonName, $namesToIgnore) || in_array($gonName, $this->groups)) {
					continue;
				}
				$toDelete[] = $currentGon;
			}
			$this->gonList = array_delete($toDelete, $this->gonList);
		}
		// add groups that are not yet in groups of names
		foreach ($this->groups as $currentName) {
			if (in_array($currentName, $namesToIgnore)) {
				continue;
			}
			$found = false;
			foreach ($this->gonList as $currentGon) {
				if ($currentName == $this->getGonName($currentGon, $allGons)) {
					$found = true;
					break;
				}
			}
			if ($found) {
				continue;
			}
			foreach ($allGons as $currentGon) {
				if ($currentName == $this->getGonName($currentGon['dn'], $allGons)) {
					$this->gonList[] = $currentGon['dn'];
					break;
				}
			}
		}
	}

	/**
	 * Syncs the group of names to Unix groups.
	 *
	 * @param ConfiguredType $type type
	 */
	private function manualSyncGonToUnix($type): void {
		$allGons = $this->findGroupOfNames();
		$modules = $type->getModules();
		$allGroups = $this->findGroups($modules);
		foreach ($allGroups as $index => $groupData) {
			$allGroups[$index] = $groupData[1];
		}
		$namesToIgnore = [];
		if (!empty($this->moduleSettings['posixAccount_' . $type->getId() . '_syncGroupsExclusions'])) {
			$namesToIgnore = $this->moduleSettings['posixAccount_' . $type->getId() . '_syncGroupsExclusions'];
			$namesToIgnore = array_map(trim(...), $namesToIgnore);
		}
		// remove all groups that are not in group of names
		if (isset($_POST['syncDeleteGroups']) && ($_POST['syncDeleteGroups'] == 'on')) {
			$toDelete = [];
			foreach ($this->groups as $currentName) {
				if (in_array($currentName, $namesToIgnore)) {
					continue;
				}
				$found = false;
				foreach ($this->gonList as $currentGon) {
					$gonName = $this->getGonName($currentGon, $allGons);
					if ($gonName == $currentName) {
						$found = true;
						break;
					}
				}
				if (!$found) {
					$toDelete[] = $currentName;
				}
			}
			$this->groups = array_delete($toDelete, $this->groups);
		}
		// add groups that are not yet in Unix groups
		foreach ($this->gonList as $currentGon) {
			$gonName = $this->getGonName($currentGon, $allGons);
			if (in_array($gonName, $namesToIgnore)) {
				continue;
			}
			if (!in_array($gonName, $this->groups) && in_array($gonName, $allGroups)) {
				$this->groups[] = $gonName;
			}
		}
	}

	/**
	 * Syncs the Windows to Unix groups.
	 *
	 * @param ConfiguredType $type type
	 */
	private function manualSyncWindowsToUnix($type): void {
		$windowsGroups = $this->getAccountContainer()->getAccountModule('windowsUser')->getGroupList();
		$allWindowsGroups = searchLDAPByAttribute('gidNumber', '*', null, ['cn'], ['group']);
		$allGroups = $this->findGroups($modules);
		foreach ($allGroups as $index => $groupData) {
			$allGroups[$index] = $groupData[1];
		}
		$namesToIgnore = [];
		if (!empty($this->moduleSettings['posixAccount_' . $type->getId() . '_syncGroupsExclusions'])) {
			$namesToIgnore = $this->moduleSettings['posixAccount_' . $type->getId() . '_syncGroupsExclusions'];
			$namesToIgnore = array_map(trim(...), $namesToIgnore);
		}
		// remove all groups that are not in Windows groups
		if (isset($_POST['syncDeleteGroups']) && ($_POST['syncDeleteGroups'] == 'on')) {
			$toDelete = [];
			foreach ($this->groups as $currentName) {
				if (in_array($currentName, $namesToIgnore)) {
					continue;
				}
				$found = false;
				foreach ($windowsGroups as $currentWindowsGroup) {
					$windowsGroupName = $this->getWindowsGroupName($allWindowsGroups, $currentWindowsGroup);
					if ($windowsGroupName == $currentName) {
						$found = true;
						break;
					}
				}
				if (!$found) {
					$toDelete[] = $currentName;
				}
			}
			$this->groups = array_delete($toDelete, $this->groups);
		}
		// add groups that are not yet in Unix groups
		foreach ($windowsGroups as $currentWindowsGroup) {
			$windowsGroupName = $this->getWindowsGroupName($allWindowsGroups, $currentWindowsGroup);
			if (in_array($windowsGroupName, $namesToIgnore)) {
				continue;
			}
			if (!in_array($windowsGroupName, $this->groups) && in_array($windowsGroupName, $allGroups)) {
				$this->groups[] = $windowsGroupName;
			}
		}
	}

	/**
	 * Returns the cn of the given group of names.
	 *
	 * @param string $dn DN of group of names
	 * @param array<string, string[]|string>[] $allGons list of all group of names
	 * @return string|null cn value
	 */
	public function getGonName($dn, &$allGons): ?string {
		if (!empty($allGons[$dn]['cn'][0])) {
			return $allGons[$dn]['cn'][0];
		}
		return extractRDNValue($dn);
	}

	/**
	 * Returns the Windows group name.
	 *
	 * @param array<string, string[]|string>[] $allWindowsGroups LDAP data of all Windows groups
	 * @param string $dn DN
	 * @return string|null group name
	 */
	private function getWindowsGroupName(&$allWindowsGroups, $dn): ?string {
		foreach ($allWindowsGroups as $data) {
			if ($data['dn'] == $dn) {
				return $data['cn'][0];
			}
		}
		return null;
	}

	/**
	 * Processes user input of the homedir check page.
	 * It checks if all input values are correct and updates the associated LDAP attributes.
	 *
	 * @return array<string|string[]>[] list of info/error messages
	 */
	public function process_homedir(): array {
		$return = [];
		// get list of lamdaemon servers
		$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
		$modules = $this->getAccountContainer()->get_type()->getModules();
		$homeDirAttr = $this->getHomedirAttrName($modules);
		for ($i = 0; $i < count($lamdaemonServers); $i++) {
			if (isset($_POST['form_subpage_' . static::class . '_homedir_create_' . $i])) {
				$remote = new Remote();
				try {
					$remote->connect($lamdaemonServers[$i]);
				}
				catch (LAMException $e) {
					$return[] = ['ERROR', $e->getTitle(), $e->getMessage()];
					continue;
				}
				$result = self::createHomeDirectory($remote, $lamdaemonServers[$i], $this->attributes['uid'][0],
					$this->attributes[$homeDirAttr][0], $this->attributes['uidNumber'][0],
					$this->attributes['gidNumber'][0], $_SESSION['config']->get_scriptRights());
				$remote->disconnect();
				// lamdaemon results
				if (!empty($result)) {
					$singleresult = explode(",", $result);
					if (in_array($singleresult[0], ['ERROR', 'WARN', 'INFO'], true)) {
						$return[] = $singleresult;
					}
				}
			}
			elseif (isset($_POST['form_subpage_' . static::class . '_homedir_delete_' . $i])) {
				$remote = new Remote();
				try {
					$remote->connect($lamdaemonServers[$i]);
				}
				catch (LAMException $e) {
					$return[] = ['ERROR', $e->getTitle(), $e->getMessage()];
					continue;
				}
				$result = $remote->execute(
					implode(
						self::$SPLIT_DELIMITER,
						[
							$this->attributes['uid'][0],
							"home",
							"rem",
							$lamdaemonServers[$i]->getHomeDirPrefix() . $this->attributes[$homeDirAttr][0],
							$this->attributes['uidNumber'][0]
						]
					));
				$remote->disconnect();
				// lamdaemon results
				if (!empty($result)) {
					$singleresult = explode(",", $result);
					if (in_array($singleresult[0], ['ERROR', 'WARN', 'INFO'], true)) {
						$return[] = $singleresult;
					}
				}
			}
		}
		return $return;
	}

	/**
	 * {@inheritdoc}
	 */
	public function getWildcardTargetAttributeNames(): array {
		return ['cn', 'gecos', 'homeDirectory'];
	}

	/**
	 * {@inheritDoc}
	 */
	public function display_html_attributes(): htmlElement|array {
		$return = new htmlResponsiveRow();
		$this->checkForInvalidConfiguration($return);
		$modules = $this->getAccountContainer()->get_type()->getModules();
		$typeId = $this->getAccountContainer()->get_type()->getId();
		if (!$this->isOptional($modules) || $this->skipObjectClass() || (isset($this->attributes['objectClass']) && in_array('posixAccount', $this->attributes['objectClass']))) {
			$this->getAccountContainer()->replaceWildcardsInArray($this->getWildcardTargetAttributeNames(), $this->attributes);
			$homeDirAttr = $this->getHomedirAttrName($modules);
			$allowToCreateGroupWithUserName = $this->getAccountContainer()->isNewAccount
				&& $this->allowsToCreateGroupWithSameName();
			$groupList = $this->findGroups($modules); // list of all group names
			$groups = [];
			for ($i = 0; $i < count($groupList); $i++) {
				$groups[$groupList[$i][1]] = $groupList[$i][0];
			}
			$groups = natCaseKeySort($groups);
			if ($allowToCreateGroupWithUserName) {
				$groups = [_('Create group with same name') => self::CREATE_GROUP_WITH_SAME_NAME] + $groups;
			}
			if (empty($groups)) {
				$return->add(new htmlStatusMessage("ERROR", _('No Unix groups found in LDAP! Please create one first.')));
				return $return;
			}
			$shelllist = $this->getShells(); // list of all valid shells

			// set default values
			if (empty($this->attributes['uid'][0])) {
				if ($this->getAccountContainer()->getAccountModule('inetOrgPerson') != null) {
					// fill default value for user ID with first/last name
					$attrs = $this->getAccountContainer()->getAccountModule('inetOrgPerson')->getAttributes();
					$this->attributes['uid'][0] = $this->getUserNameSuggestion($attrs, $typeId);
					$firstSuggestion = $this->attributes['uid'][0];
					if (!empty($this->attributes['uid'][0]) && $this->userNameExists($this->attributes['uid'][0], $typeId)) {
						while ($this->userNameExists($this->attributes['uid'][0], $typeId)) {
							$this->attributes['uid'][0] = $this->getNextUserName($this->attributes['uid'][0], array_keys($this->getAccountContainer()->getAccountModules()));
						}
						$users = $this->getUserNames($typeId);
						$msg = new htmlStatusMessage($this->messages['uid'][5][0],
							$this->messages['uid'][5][1], $this->messages['uid'][5][2],
							[htmlspecialchars($users[$firstSuggestion])]);
						$return->add($msg);
					}
				}
				elseif ($this->getAccountContainer()->getAccountModule('windowsUser') != null) {
					// fill default value for user ID with AD user name
					$attrs = $this->getAccountContainer()->getAccountModule('windowsUser')->getAttributes();
					if (!empty($attrs['userPrincipalName'][0])) {
						$parts = explode('@', $attrs['userPrincipalName'][0]);
						$this->attributes['uid'][0] = $parts[0];
					}
				}
			}
			if ($this->manageCn($modules) && (!isset($this->attributes['cn'][0]) || ($this->attributes['cn'][0] == ''))) {
				// set a default value for common name
				if (($this->get_scope() == 'host') && isset($_POST['uid'])) {
					if (str_ends_with($_POST['uid'], '$')) {
						$this->attributes['cn'][0] = substr($_POST['uid'], 0, strlen($_POST['uid']) - 1);
					}
					else {
						$this->attributes['cn'][0] = $_POST['uid'];
					}
				}
				elseif ($this->getAccountContainer()->getAccountModule('inetOrgPerson') != null) {
					$attrs = $this->getAccountContainer()->getAccountModule('inetOrgPerson')->getAttributes();
					if (!empty($attrs['givenName'][0])) {
						$this->attributes['cn'][0] = $attrs['givenName'][0] . " " . $attrs['sn'][0];
					}
					elseif (!empty($attrs['sn'][0])) {
						$this->attributes['cn'][0] = $attrs['sn'][0];
					}
					else {
						$this->attributes['cn'][0] = $_POST['uid'];
					}
				}
				elseif (isset($_POST['uid'])) {
					$this->attributes['cn'][0] = $_POST['uid'];
				}
			}

			$uidLabel = _("User name");
			if ($this->get_scope() == 'host') {
				$uidLabel = _("Host name");
			}
			$uidInput = $this->addSimpleInputTextField($return, 'uid', $uidLabel, true);
			$uidInput->setFieldMaxLength(100);
			$uidHelpId = ($this->get_scope() === 'user') ? 'uidUser' : 'uidHost';
			$uidInput->setHelpId($uidHelpId);

			if ($this->manageCn($modules)) {
				$cnHelpId = ($this->get_scope() === 'user') ? 'cnUser' : 'cnHost';
				$cnIds = [];
				$this->addMultiValueInputTextField($return, 'cn', _("Common name"), false,
					null, false, null, null, $cnIds, '', $cnHelpId);
			}
			$uidNumber = '';
			if (isset($this->attributes['uidNumber'][0])) {
				$uidNumber = $this->attributes['uidNumber'][0];
			}
			$uidNumberInput = new htmlResponsiveInputField(_('UID number'), 'uidNumber', $uidNumber, 'uidNumber');
			$uidNumberInput->setFieldMaxLength(20);
			$uidNumberInput->setMinimumAndMaximumNumber();
			$return->add($uidNumberInput);
			if (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos')) {
				$gecos = '';
				if (isset($this->attributes['gecos'][0])) {
					$gecos = $this->attributes['gecos'][0];
				}
				$gecosHelpId = ($this->get_scope() === 'user') ? 'gecosUser' : 'gecosHost';
				$return->add(new htmlResponsiveInputField(_('Gecos'), 'gecos', $gecos, $gecosHelpId));
			}
			$primaryGroup = [];
			if (isset($this->attributes['gidNumber'][0])) {
				$primaryGroup = [$this->attributes['gidNumber'][0]];
			}
			$gidNumberHelpId = ($this->get_scope() === 'user') ? 'gidNumberUser' : 'gidNumberHost';
			$gidNumberSelect = new htmlResponsiveSelect('gidNumber', $groups, $primaryGroup, _('Primary group'), $gidNumberHelpId);
			$gidNumberSelect->setHasDescriptiveElements(true);
			$gidNumberSelect->setSortElements(false);
			$return->add($gidNumberSelect);

			if ($this->get_scope() == 'user') {
				// additional groups
				if (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegon') || !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hideposixGroups')) {
					$return->addLabel(new htmlOutputText(_('Additional groups')));
					$additionalGroups = new htmlGroup();
					$additionalGroups->addElement(new htmlAccountPageButton(static::class, 'group', 'open', _('Edit groups')));
					$additionalGroups->addElement(new htmlHelpLink('addgroup'));
					$return->addField($additionalGroups);
				}
				// home directory
				$homeDir = $this->attributes[$homeDirAttr][0] ?? '';
				$homedirInput = new htmlResponsiveInputField(_('Home directory'), 'homeDirectory', $homeDir, 'homeDirectory');
				$homedirInput->setRequired(true);
				$return->add($homedirInput);
				if (($_SESSION['config']->get_scriptPath() != null) && ($_SESSION['config']->get_scriptPath() != '')) {
					if ($this->getAccountContainer()->isNewAccount) {
						// get list of lamdaemon servers
						$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
						$homeDirLabel = new htmlOutputText(_('Create home directory'));
						$return->addLabel($homeDirLabel);
						$homeServerContainer = new htmlResponsiveRow();
						for ($h = 0; $h < count($lamdaemonServers); $h++) {
							$createHomedirGroup = new htmlGroup();
							$createHomedirGroup->addElement(new htmlInputCheckbox('createhomedir_' . $h, in_array($lamdaemonServers[$h]->getServer(), $this->lamdaemonServers)));
							$createHomedirGroup->addElement(new htmlOutputText($lamdaemonServers[$h]->getLabel()));
							if ($h === 0) {
								$createHomedirGroup->addElement(new htmlSpacer('0.2rem'));
								$homeDirHelp = new htmlHelpLink('createhomedir');
								$createHomedirGroup->addElement($homeDirHelp);
							}
							$homeServerContainer->add($createHomedirGroup);
						}
						$return->addField($homeServerContainer);
					}
					else {
						$return->addLabel(new htmlOutputText('&nbsp;', false));
						$return->addField(new htmlAccountPageButton(static::class, 'homedir', 'open', _('Check home directories')));
					}
				}
				$selectedShell = [];
				if (isset($this->attributes['loginShell'][0])) {
					$selectedShell = [$this->attributes['loginShell'][0]];
					if (!in_array($this->attributes['loginShell'][0], $shelllist)) {
						$shelllist[] = $this->attributes['loginShell'][0];
					}
				}
				$return->add(new htmlResponsiveSelect('loginShell', $shelllist, $selectedShell, _('Login shell'), 'loginShell'));
			}
			// password buttons
			if (checkIfWriteAccessIsAllowed($this->get_scope())
				&& isset($this->attributes[$this->getPasswordAttrName($modules)][0])
				&& $this->isPasswordManaged()) {
				$return->addLabel(new htmlOutputText(_('Password')));
				$pwdContainer = new htmlGroup();
				if (pwd_is_enabled($this->attributes[$this->getPasswordAttrName($modules)][0])) {
					$pwdContainer->addElement(new htmlButton('lockPassword', _('Lock password')));
				}
				else {
					$pwdContainer->addElement(new htmlButton('unlockPassword', _('Unlock password')));
				}
				$pwdContainer->addElement(new htmlButton('removePassword', _('Remove password')));
				$return->addField($pwdContainer);
			}
			// remove button
			if ($this->isOptional($modules) && !$this->skipObjectClass()) {
				$return->addVerticalSpacer('2rem');
				$remButton = new htmlButton('remObjectClass', _('Remove Unix extension'));
				$remButton->setCSSClasses(['lam-danger']);
				$return->add($remButton, 12, 12, 12, 'text-center');
			}
		}
		else {
			// add button
			$return->add(new htmlButton('addObjectClass', _('Add Unix extension')));
		}
		return $return;
	}

	/**
	 * Checks if the configuration is valid and prints an error if not.
	 *
	 * @param htmlResponsiveRow $content content area
	 */
	private function checkForInvalidConfiguration(htmlResponsiveRow $content): void {
		$typeId = $this->getAccountContainer()->get_type()->getId();
		if ($this->get_scope() == 'user') {
			$generatorOption = 'posixAccount_' . $typeId . '_uidGeneratorUsers';
		}
		else {
			$generatorOption = 'posixAccount_' . $typeId . '_uidGeneratorHosts';
		}
		if (empty($this->moduleSettings[$generatorOption])) {
			$message = new htmlStatusMessage('ERROR', _('Invalid configuration detected. Please edit your server profile (module settings) and fill all required fields.'));
			$content->add($message);
		}
	}

	/**
	 * Displays the delete homedir option for the delete page.
	 *
	 * @return htmlElement meta HTML code
	 */
	public function display_html_delete() {
		$return = new htmlResponsiveRow();
		if ($this->get_scope() == 'user' && ($_SESSION['config']->get_scriptPath() != null)) {
			$return->add(new htmlResponsiveInputCheckbox('deletehomedir', true, _('Delete home directory'), 'deletehomedir'));
		}
		$typeManager = new TypeManager();
		$sudoTypes = $typeManager->getConfiguredTypesForScope('sudo');
		if (($this->get_scope() == 'user') && !empty($sudoTypes)) {
			$return->add(new htmlResponsiveInputCheckbox('deleteSudoers', true, _('Delete sudo rights'), 'deleteSudoers'));
		}
		return $return;
	}

	/**
	 * Displays the group selection.
	 *
	 * @return htmlElement meta HTML code
	 */
	public function display_html_group(): htmlElement {
		$return = new htmlResponsiveRow();
		$modules = $this->getAccountContainer()->get_type()->getModules();
		$typeId = $this->getAccountContainer()->get_type()->getId();
		$showUnix = !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hideposixGroups');
		$autoSyncGon = $this->isBooleanConfigOptionSet('posixGroup_autoSyncGon');
		if ($showUnix) {
			// load list with all groups
			$groups = $this->findGroups($modules);
			for ($i = 0; $i < count($groups); $i++) {
				$groups[$i] = $groups[$i][1];
			}
			// remove groups the user is member of from grouplist
			$groups = array_delete($this->groups, $groups);
			// Remove primary group from group list
			$group = $this->getGroupName($this->attributes['gidNumber'][0]);
			if ($group !== null) {
				$groups = array_delete([$group], $groups);
			}
			$groups = array_values($groups);

			$unixContainer = new htmlResponsiveRow();
			$unixContainer->add(new htmlSubTitle(_("Unix groups")));
			if ($autoSyncGon) {
				$this->syncGonToGroups();
				foreach ($this->groups as $group) {
					$unixContainer->add(new htmlOutputText($group));
				}
			}
			else {
				$groupsAvailable = [];
				foreach ($groups as $group) {
					$groupsAvailable[$group] = $group;
				}
				natcasesort($groupsAvailable);
				$groupsSelected = [];
				foreach ($this->groups as $group) {
					$groupsSelected[$group] = $group;
				}
				natcasesort($groupsSelected);
				$this->addDoubleSelectionArea($unixContainer, _("Selected groups"), _("Available groups"),
					$groupsSelected, [], $groupsAvailable, [], 'groups', false, true);
			}

			$return->add($unixContainer);
			$return->addVerticalSpacer('3rem');
		}

		$showGon = self::areGroupOfNamesActive() && !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegon');
		if ($showGon) {
			$gons = $this->findGroupOfNames();

			$gonContainer = new htmlResponsiveRow();
			$gonContainer->add(new htmlSubTitle(_("Groups of names")));

			$selectedGons = [];
			for ($i = 0; $i < count($this->gonList); $i++) {
				if (isset($gons[$this->gonList[$i]])) {
					$selectedGons[getAbstractDN($this->gonList[$i])] = $this->gonList[$i];
				}
			}
			uasort($selectedGons, compareDN(...));
			$availableGons = [];
			foreach (array_keys($gons) as $dn) {
				if (!in_array($dn, $this->gonList)) {
					$availableGons[getAbstractDN($dn)] = $dn;
				}
			}
			uasort($availableGons, compareDN(...));

			$this->addDoubleSelectionArea($gonContainer, _("Selected groups"), _("Available groups"),
				$selectedGons, [], $availableGons, [], 'gon', true, true);

			$return->add($gonContainer);
			$return->addVerticalSpacer('3rem');
		}

		$showGonSync = $showGon && !$autoSyncGon;
		$showUnixSync = $showUnix && !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_syncGroups');
		$moduleList = $this->getAccountContainer()->get_type()->getModules();
		$showWindowsSync = $this->isWindows($moduleList);
		if ($showUnixSync && ($showGonSync || $showWindowsSync)) {
			$return->add(new htmlSubTitle(_('Sync groups')));
			$return->add(new htmlResponsiveInputCheckbox('syncDeleteGroups', true, _('Delete non-matching entries')));
			$return->addVerticalSpacer('1rem');
			if ($showGonSync) {
				$syncButtons = new htmlGroup();
				$u2gonButton = new htmlAccountPageButton(static::class, 'group', 'syncU2GON', _('Sync Unix to group of names'));
				$syncButtons->addElement($u2gonButton);
				$syncButtons->addElement(new htmlSpacer('2rem', null));
				$gon2uButton = new htmlAccountPageButton(static::class, 'group', 'syncGON2U', _('Sync group of names to Unix'));
				$syncButtons->addElement($gon2uButton);
				$return->add($syncButtons, 12, 12, 12, 'text-center');
				if ($showWindowsSync) {
					$syncButtons->addElement(new htmlSpacer('2rem', null));
				}
			}
			if ($showWindowsSync) {
				$syncButtons = new htmlGroup();
				$gon2uButton = new htmlAccountPageButton(static::class, 'group', 'syncWin2U', _('Sync Windows to Unix'));
				$syncButtons->addElement($gon2uButton);
				$return->add($syncButtons, 12, 12, 12, 'text-center');
			}
		}

		$return->addVerticalSpacer('2rem');
		$backButton = new htmlAccountPageButton(static::class, 'attributes', 'back', _('Back'));
		$return->add($backButton);
		return $return;
	}

	/**
	 * Displays the delete homedir option for the homedir page.
	 *
	 * @return htmlElement meta HTML code
	 */
	public function display_html_homedir() {
		$modules = $this->getAccountContainer()->get_type()->getModules();
		$homeDirAttr = $this->getHomedirAttrName($modules);
		$return = new htmlResponsiveRow();
		$return->addLabel(new htmlOutputText(_('Home directory')));
		$return->addField(new htmlOutputText($this->attributes[$homeDirAttr][0]));
		$return->addVerticalSpacer('2rem');
		// get list of lamdaemon servers
		$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
		for ($i = 0; $i < count($lamdaemonServers); $i++) {
			$label = $lamdaemonServers[$i]->getLabel();
			$remote = new Remote();
			try {
				$remote->connect($lamdaemonServers[$i]);
			}
			catch (LAMException $e) {
				$return->add(new htmlStatusMessage('ERROR', $e->getTitle(), $e->getMessage()));
				continue;
			}
			$result = $remote->execute(
				implode(
					self::$SPLIT_DELIMITER,
					[
						$this->attributes['uid'][0],
						"home",
						"check",
						$lamdaemonServers[$i]->getHomeDirPrefix() . $this->attributes[$homeDirAttr][0]]
				));
			$remote->disconnect();
			// lamdaemon results
			if (!empty($result)) {
				$returnValue = trim($result);
				if ($returnValue === 'ok') {
					$return->addLabel(new htmlOutputText($label));
					$okGroup = new htmlGroup();
					$okGroup->addElement(new htmlImage('../../graphics/pass.svg', '16', '16'));
					$okGroup->addElement(new htmlSpacer('5px', null));
					$okGroup->addElement(new htmlAccountPageButton(static::class, 'homedir', 'delete_' . $i, _('Delete')));
					$return->addField($okGroup);
				}
				elseif ($returnValue === 'missing') {
					$return->addLabel(new htmlOutputText($label));
					$failGroup = new htmlGroup();
					$failGroup->addElement(new htmlImage('../../graphics/del.svg', '16', '16'));
					$failGroup->addElement(new htmlSpacer('5px', null));
					$failGroup->addElement(new htmlAccountPageButton(static::class, 'homedir', 'create_' . $i, _('Create')));
					$return->addField($failGroup);
				}
				elseif (trim($returnValue) !== '') {
					$messageParams = explode(",", $returnValue);
					if (isset($messageParams[2])) {
						$message = new htmlStatusMessage($messageParams[0], htmlspecialchars($messageParams[1]), htmlspecialchars($messageParams[2]));
					}
					elseif (in_array($messageParams[0], ['ERROR', 'WARN', 'INFO'], true)) {
						$message = new htmlStatusMessage($messageParams[0], htmlspecialchars($messageParams[1]));
					}
					else {
						$message = new htmlStatusMessage('WARN', htmlspecialchars($messageParams[0]));
					}
					$return->add($message);
				}
			}
		}
		$return->addVerticalSpacer('2rem');
		$return->add(new htmlAccountPageButton(static::class, 'attributes', 'back', _('Back')), 12, 12, 12, 'text-center');
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function get_profileOptions(string $typeId): ?htmlResponsiveRow {
		$return = new htmlResponsiveRow();
		$typeManager = new TypeManager();
		$modules = $typeManager->getConfiguredType($typeId)->getModules();
		$groupList = $this->findGroups($modules);
		$groups = [];
		for ($i = 0; $i < count($groupList); $i++) {
			$groups[$groupList[$i][1]] = $groupList[$i][1];
		}
		$groups = natCaseKeySort($groups);
		if ($this->get_scope() == 'user') {
			// primary Unix group
			$primaryGroups = $groups;
			$allowToCreateGroupWithUserName = $this->allowsToCreateGroupWithSameName($typeId);
			if ($allowToCreateGroupWithUserName) {
				$primaryGroups = [_('Create group with same name') => self::CREATE_GROUP_WITH_SAME_NAME] + $primaryGroups;
			}
			$primaryGroupSelect = new htmlResponsiveSelect('posixAccount_primaryGroup', $primaryGroups, [], _('Primary group'), 'gidNumberUser');
			$primaryGroupSelect->setHasDescriptiveElements(true);
			$primaryGroupSelect->setSortElements(false);
			$return->add($primaryGroupSelect);
			// additional group memberships
			$addGroupSelect = new htmlResponsiveSelect('posixAccount_additionalGroup', $groups, [], _('Additional groups'), 'addgroup', 10);
			$addGroupSelect->setMultiSelect(true);
			$addGroupSelect->setTransformSingleSelect(false);
			$addGroupSelect->setHasDescriptiveElements(true);
			$addGroupSelect->setSortElements(false);
			$return->add($addGroupSelect);
			// group of names
			if (self::areGroupOfNamesActive()) {
				$gons = $this->findGroupOfNames();
				$gonList = [];
				foreach ($gons as $dn => $attr) {
					$gonList[$attr['cn'][0]] = $dn;
				}
				$gonSelect = new htmlResponsiveSelect('posixAccount_gon', $gonList, [], _('Groups of names'), 'addgroup', 10);
				$gonSelect->setHasDescriptiveElements(true);
				$gonSelect->setMultiSelect(true);
				$gonSelect->setTransformSingleSelect(false);
				$return->add($gonSelect);
			}
			// common name
			if ($this->manageCn($modules)) {
				$return->add(new htmlResponsiveInputField(_('Common name'), 'posixAccount_cn', '', 'cnUser'));
			}
			// gecos
			$return->add(new htmlResponsiveInputField(_('Gecos'), 'posixAccount_gecos', '$firstname $lastname', 'gecosUser'));
			// home directory
			$return->add(new htmlResponsiveInputField(_('Home directory'), 'posixAccount_homeDirectory', '/home/$user', 'homeDirectory'));
			// login shell
			$shelllist = $this->getShells(); // list of all valid shells
			$return->add(new htmlResponsiveSelect('posixAccount_loginShell', $shelllist, ["/bin/bash"], _('Login shell'), 'loginShell'));
			// lamdaemon settings
			if ($_SESSION['config']->get_scriptPath() != null) {
				$return->add(new htmlSubTitle(_('Create home directory')));
				$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
				for ($h = 0; $h < count($lamdaemonServers); $h++) {
					$server = $lamdaemonServers[$h]->getServer();
					$label = $lamdaemonServers[$h]->getLabel();
					$return->add(new htmlResponsiveInputCheckbox('posixAccount_createHomedir_' . $h, in_array($server, $this->lamdaemonServers), $label, 'createhomedir', false));
				}
			}
		}
		elseif ($this->get_scope() == 'host') {
			// primary Unix group
			$primaryGroupSelect = new htmlResponsiveSelect('posixAccount_primaryGroup', $groups, [], _('Primary group'), 'gidNumberHost');
			$primaryGroupSelect->setHasDescriptiveElements(true);
			$primaryGroupSelect->setSortElements(false);
			$return->add($primaryGroupSelect);
		}
		if ($this->isOptional($modules)) {
			$return->add(new htmlResponsiveInputCheckbox('posixAccount_addExt', false, _('Automatically add this extension'), 'autoAdd'));
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function load_profile(array $profile): void {
		// profile mappings in meta data
		parent::load_profile($profile);
		$modules = $this->getAccountContainer()->get_type()->getModules();
		// cn
		if ($this->manageCn($modules) && !empty($profile['posixAccount_cn'][0])) {
			$this->attributes['cn'][0] = $profile['posixAccount_cn'][0];
		}
		// home directory
		$homeDirAttr = $this->getHomedirAttrName($modules);
		if (!empty($profile['posixAccount_homeDirectory'][0])) {
			$this->attributes[$homeDirAttr][0] = $profile['posixAccount_homeDirectory'][0];
		}
		// gecos
		if (!empty($profile['posixAccount_gecos'][0])) {
			$this->attributes['gecos'][0] = $profile['posixAccount_gecos'][0];
		}
		// special profile options
		// GID
		if (isset($profile['posixAccount_primaryGroup'][0])) {
			if ($this->allowsToCreateGroupWithSameName() && ($profile['posixAccount_primaryGroup'][0] === self::CREATE_GROUP_WITH_SAME_NAME)) {
				$this->attributes['gidNumber'][0] = self::CREATE_GROUP_WITH_SAME_NAME;
			}
			else {
				$gid = $this->getGID($profile['posixAccount_primaryGroup'][0]);
				if ($gid != null) {
					$this->attributes['gidNumber'][0] = $gid;
				}
			}
		}
		// other group memberships
		if (isset($profile['posixAccount_additionalGroup'][0])) {
			$this->groups = $profile['posixAccount_additionalGroup'];
		}
		// group of names
		if (isset($profile['posixAccount_gon'][0])) {
			$this->gonList = $profile['posixAccount_gon'];
		}
		// lamdaemon
		if (($this->get_scope() == 'user') && $this->getAccountContainer()->isNewAccount) {
			$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
			$this->lamdaemonServers = [];
			for ($h = 0; $h < count($lamdaemonServers); $h++) {
				if (isset($profile['posixAccount_createHomedir_' . $h][0]) && ($profile['posixAccount_createHomedir_' . $h][0] == 'true')) {
					$this->lamdaemonServers[] = $lamdaemonServers[$h]->getServer();
				}
			}
		}
		// add extension
		if (isset($profile['posixAccount_addExt'][0])
			&& ($profile['posixAccount_addExt'][0] == "true")
			&& !$this->skipObjectClass()
			&& !in_array('posixAccount', $this->attributes['objectClass'])) {
			$this->attributes['objectClass'][] = 'posixAccount';
		}
	}

	/**
	 * {@inheritDoc}
	 */
	public function get_pdfFields(string $typeId): array {
		$fields = parent::get_pdfFields($typeId);
		$typeManager = new TypeManager();
		$modules = $typeManager->getConfiguredType($typeId)->getModules();
		if ($this->manageCn($modules)) {
			$fields['cn'] = _('Common name');
		}
		if (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos')) {
			$fields['gecos'] = _('Gecos');
		}
		return $fields;
	}

	/**
	 * {@inheritDoc}
	 */
	public function get_pdfEntries(array $pdfKeys, string $typeId): array {
		$uidLabel = _('User name');
		if ($this->get_scope() == 'host') {
			$uidLabel = _('Host name');
		}
		$additionalGroups = [];
		if (!empty($this->groups)) {
			$additionalGroups = $this->groups;
			natcasesort($additionalGroups);
		}
		$modules = $this->getAccountContainer()->get_type()->getModules();
		$homeDirAttr = $this->getHomedirAttrName($modules);
		$return = [];
		if (isset($this->attributes['gidNumber'][0])) {
			$this->addPDFKeyValue($return, 'primaryGroup', _('Primary group'), $this->getGroupName($this->attributes['gidNumber'][0]));
		}
		$this->addPDFKeyValue($return, 'additionalGroups', _('Additional groups'), implode(", ", $additionalGroups));
		$this->addSimplePDFField($return, 'uid', $uidLabel);
		$this->addSimplePDFField($return, 'cn', _('Common name'));
		$this->addSimplePDFField($return, 'uidNumber', _('UID number'));
		$this->addSimplePDFField($return, 'gidNumber', _('GID number'));
		$this->addSimplePDFField($return, 'homeDirectory', _('Home directory'), $homeDirAttr);
		$this->addSimplePDFField($return, 'loginShell', _('Login shell'));
		$this->addSimplePDFField($return, 'gecos', _('Gecos'));
		if (self::areGroupOfNamesActive()) {
			$gons = [];
			for ($i = 0; $i < count($this->gonList); $i++) {
				$gons[] = $this->gonList[$i];
			}
			usort($gons, compareDN(...));
			$gonCount = count($gons);
			for ($i = 0; $i < $gonCount; $i++) {
				$gons[$i] = getAbstractDN($gons[$i]);
			}
			$this->addPDFKeyValue($return, 'gon', _('Groups of names'), $gons, "\n");
		}
		if ($this->clearTextPassword !== null) {
			$this->addPDFKeyValue($return, 'userPassword', _('Password'), $this->clearTextPassword);
		}
		elseif (isset($this->attributes['INFO.userPasswordClearText'])) {
			$this->addPDFKeyValue($return, 'userPassword', _('Password'), $this->attributes['INFO.userPasswordClearText']);
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function get_configOptions(array $scopes, array $allScopes): htmlElement|array {
		$typeManager = new TypeManager($_SESSION['conf_config']);
		$isWindows = array_key_exists('windowsUser', $allScopes);
		$return = [];
		$generatorOptions = [
			_('Fixed range') => 'range',
			_('Samba ID pool') => 'sambaPool',
			_('Windows domain info') => 'windowsDomain',
			_('Magic number') => 'magicNumber'
		];
		$hasUserConfig = false;
		$hasHostConfig = false;
		foreach ($scopes as $typeId) {
			if (getScopeFromTypeId($typeId) === 'user') {
				$hasUserConfig = true;
			}
			elseif (getScopeFromTypeId($typeId) === 'host') {
				$hasHostConfig = true;
			}
		}
		if ($hasUserConfig) {
			// user options
			$configUserContainer = new htmlResponsiveRow();
			$configUserContainer->add(new htmlSubTitle(_("Users")));
			foreach ($allScopes[static::class] as $typeId) {
				if (getScopeFromTypeId($typeId) !== 'user') {
					continue;
				}
				if (count($allScopes[static::class]) > 1) {
					$title = new htmlDiv(null, new htmlOutputText($typeManager->getConfiguredType($typeId)->getAlias()));
					$title->setCSSClasses(['bold', 'responsiveLabel']);
					$configUserContainer->add($title, 12, 6);
					$configUserContainer->add(new htmlOutputText('&nbsp;', false), 0, 6);
				}
				$uidGeneratorSelect = new htmlResponsiveSelect('posixAccount_' . $typeId . '_uidGeneratorUsers', $generatorOptions, ['range'], _('UID generator'), 'uidGenerator');
				$uidGeneratorSelect->setHasDescriptiveElements(true);
				$uidGeneratorSelect->setTableRowsToHide([
					'range' => ['posixAccount_' . $typeId . '_sambaIDPoolDNUsers', 'posixAccount_' . $typeId . '_windowsIDPoolDNUsers',
						'posixAccount_' . $typeId . '_magicNumberUser'],
					'sambaPool' => ['posixAccount_' . $typeId . '_minUID', 'posixAccount_' . $typeId . '_maxUID',
						'posixAccount_' . $typeId . '_windowsIDPoolDNUsers', 'posixAccount_' . $typeId . '_magicNumberUser'],
					'windowsDomain' => ['posixAccount_' . $typeId . '_minUID', 'posixAccount_' . $typeId . '_maxUID',
						'posixAccount_' . $typeId . '_sambaIDPoolDNUsers', 'posixAccount_' . $typeId . '_magicNumberUser'],
					'magicNumber' => ['posixAccount_' . $typeId . '_minUID', 'posixAccount_' . $typeId . '_maxUID',
						'posixAccount_' . $typeId . '_windowsIDPoolDNUsers', 'posixAccount_' . $typeId . '_sambaIDPoolDNUsers']
				]);
				$uidGeneratorSelect->setTableRowsToShow([
					'range' => ['posixAccount_' . $typeId . '_minUID', 'posixAccount_' . $typeId . '_maxUID'],
					'sambaPool' => ['posixAccount_' . $typeId . '_sambaIDPoolDNUsers'],
					'windowsDomain' => ['posixAccount_' . $typeId . '_windowsIDPoolDNUsers'],
					'magicNumber' => ['posixAccount_' . $typeId . '_magicNumberUser']
				]);
				$configUserContainer->add($uidGeneratorSelect);
				$uidUsersGeneratorDN = new htmlResponsiveInputField(_('Samba ID pool DN'), 'posixAccount_' . $typeId . '_sambaIDPoolDNUsers', null, 'sambaIDPoolDN');
				$uidUsersGeneratorDN->setRequired(true);
				$configUserContainer->add($uidUsersGeneratorDN);
				$uidUsersGeneratorWinDN = new htmlResponsiveInputField(_('Windows domain info DN'), 'posixAccount_' . $typeId . '_windowsIDPoolDNUsers', null, 'windowsIDPoolDN');
				$uidUsersGeneratorWinDN->setRequired(true);
				$configUserContainer->add($uidUsersGeneratorWinDN);
				$minUid = new htmlResponsiveInputField(_('Minimum UID number'), 'posixAccount_' . $typeId . '_minUID', null, 'minMaxUser');
				$minUid->setRequired(true);
				$configUserContainer->add($minUid);
				$maxUid = new htmlResponsiveInputField(_('Maximum UID number'), 'posixAccount_' . $typeId . '_maxUID', null, 'minMaxUser');
				$maxUid->setRequired(true);
				$configUserContainer->add($maxUid);
				$magicNumberUser = new htmlResponsiveInputField(_('Magic number'), 'posixAccount_' . $typeId . '_magicNumberUser', null, 'magicNumber');
				$magicNumberUser->setRequired(true);
				$configUserContainer->add($magicNumberUser);
				$configUserContainer->add(new htmlResponsiveInputField(_('Suffix for UID/user name check'), 'posixAccount_' . $typeId . '_uidCheckSuffixUser', '', 'uidCheckSuffix'));
				$configUserContainer->add(new htmlResponsiveInputField(_('User name suggestion'), 'posixAccount_' . $typeId . '_userNameSuggestion', '@givenname@%sn%', 'userNameSuggestion'));
				$configUserContainer->addVerticalSpacer('2rem');
				$hiddenOptionsContainerHead = new htmlGroup();
				$hiddenOptionsContainerHead->addElement(new htmlOutputText(_('Hidden options')));
				$hiddenOptionsContainerHead->addElement(new htmlHelpLink('hiddenOptions'));
				$configUserContainer->add($hiddenOptionsContainerHead);
				$configUserContainer->addVerticalSpacer('0.5rem');
				$configUserContainer->add(new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_hidegecos', false, _('Gecos'), null, true), 12, 4, 4);
				$configUserContainer->add(new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_hidepassword', false, _('Password'), null, true), 12, 4, 4);
				$confActiveGONModules = array_merge($_SESSION['conf_config']->get_AccountModules('group'), $_SESSION['conf_config']->get_AccountModules('gon'));
				if (in_array('groupOfNames', $confActiveGONModules) || in_array('groupOfMembers', $confActiveGONModules) || in_array('groupOfUniqueNames', $confActiveGONModules)) {
					$configUserContainer->add(new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_hidegon', false, _('Groups of names'), null, true), 12, 4, 4);
					$configUserContainer->add(new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_hideCreateGroup', false, _('Create group with same name'), null, true), 12, 4, 4);
					$configUserContainer->add(new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_hideposixGroups', false, _('Unix groups'), null, true), 12, 4, 4);
					$syncGroupsCheckbox = new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_syncGroups', false, _('Sync groups'), null, true);
					$syncGroupsCheckbox->setTableRowsToHide(['posixAccount_' . $typeId . '_syncGroupsExclusions']);
					$configUserContainer->add($syncGroupsCheckbox, 12, 4, 4);
					$configUserContainer->add(new htmlResponsiveInputTextarea('posixAccount_' . $typeId . '_syncGroupsExclusions', '', 20, 4, _('Exclude from group sync'), 'excludeFromGroupSync'));
				}
			}
			$return[] = $configUserContainer;
		}
		// host options
		if ($hasHostConfig) {
			$configHostContainer = new htmlResponsiveRow();
			$configHostContainer->add(new htmlSubTitle(_("Hosts")));
			foreach ($allScopes[static::class] as $typeId) {
				if (getScopeFromTypeId($typeId) !== 'host') {
					continue;
				}
				if (count($allScopes[static::class]) > 1) {
					$title = new htmlDiv(null, new htmlOutputText($typeManager->getConfiguredType($typeId)->getAlias()));
					$title->setCSSClasses(['bold', 'responsiveLabel']);
					$configHostContainer->add($title, 12, 6);
					$configHostContainer->add(new htmlOutputText('&nbsp;', false), 0, 6);
				}
				$uidHostGeneratorSelect = new htmlResponsiveSelect('posixAccount_' . $typeId . '_uidGeneratorHosts', $generatorOptions, ['range'], _('UID generator'), 'uidGenerator');
				$uidHostGeneratorSelect->setHasDescriptiveElements(true);
				$uidHostGeneratorSelect->setTableRowsToHide([
					'range' => ['posixAccount_' . $typeId . '_sambaIDPoolDNHosts', 'posixAccount_' . $typeId . '_windowsIDPoolDNHosts',
						'posixAccount_' . $typeId . '_magicNumberHost'],
					'sambaPool' => ['posixAccount_' . $typeId . '_minMachine', 'posixAccount_' . $typeId . '_maxMachine',
						'posixAccount_' . $typeId . '_windowsIDPoolDNHosts', 'posixAccount_' . $typeId . '_magicNumberHost'],
					'windowsDomain' => ['posixAccount_' . $typeId . '_minMachine', 'posixAccount_' . $typeId . '_maxMachine',
						'posixAccount_' . $typeId . '_sambaIDPoolDNHosts', 'posixAccount_' . $typeId . '_magicNumberHost'],
					'magicNumber' => ['posixAccount_' . $typeId . '_minMachine', 'posixAccount_' . $typeId . '_maxMachine',
						'posixAccount_' . $typeId . '_windowsIDPoolDNHosts', 'posixAccount_' . $typeId . '_sambaIDPoolDNHosts']
				]);
				$uidHostGeneratorSelect->setTableRowsToShow([
					'range' => ['posixAccount_' . $typeId . '_minMachine', 'posixAccount_' . $typeId . '_maxMachine'],
					'sambaPool' => ['posixAccount_' . $typeId . '_sambaIDPoolDNHosts'],
					'windowsDomain' => ['posixAccount_' . $typeId . '_windowsIDPoolDNHosts'],
					'magicNumber' => ['posixAccount_' . $typeId . '_magicNumberHost']
				]);
				$configHostContainer->add($uidHostGeneratorSelect);
				$uidHostsGeneratorDN = new htmlResponsiveInputField(_('Samba ID pool DN'), 'posixAccount_' . $typeId . '_sambaIDPoolDNHosts', null, 'sambaIDPoolDN');
				$uidHostsGeneratorDN->setRequired(true);
				$configHostContainer->add($uidHostsGeneratorDN);
				$uidHostsGeneratorWinDN = new htmlResponsiveInputField(_('Windows domain info DN'), 'posixAccount_' . $typeId . '_windowsIDPoolDNHosts', null, 'windowsIDPoolDN');
				$uidHostsGeneratorWinDN->setRequired(true);
				$configHostContainer->add($uidHostsGeneratorWinDN);
				$minUid = new htmlResponsiveInputField(_('Minimum UID number'), 'posixAccount_' . $typeId . '_minMachine', null, 'minMaxHost');
				$minUid->setRequired(true);
				$configHostContainer->add($minUid);
				$maxUid = new htmlResponsiveInputField(_('Maximum UID number'), 'posixAccount_' . $typeId . '_maxMachine', null, 'minMaxHost');
				$maxUid->setRequired(true);
				$configHostContainer->add($maxUid);
				$magicNumberHost = new htmlResponsiveInputField(_('Magic number'), 'posixAccount_' . $typeId . '_magicNumberHost', null, 'magicNumber');
				$magicNumberHost->setRequired(true);
				$configHostContainer->add($magicNumberHost);
				$configHostContainer->add(new htmlResponsiveInputField(_('Suffix for UID/user name check'), 'posixAccount_' . $typeId . '_uidCheckSuffixHost', '', 'uidCheckSuffix'));
				$hiddenOptionsContainerHead = new htmlGroup();
				$hiddenOptionsContainerHead->addElement(new htmlOutputText(_('Hidden options')));
				$hiddenOptionsContainerHead->addElement(new htmlHelpLink('hiddenOptions'));
				$configHostContainer->addLabel($hiddenOptionsContainerHead);
				$configHostContainer->addField(new htmlOutputText(''));
				$configHostContainer->addVerticalSpacer('0.5rem');
				$configHostContainer->add(new htmlResponsiveInputCheckbox('posixAccount_' . $typeId . '_hidegecos', false, _('Gecos'), null, false));
				$configHostContainer->addVerticalSpacer('2rem');
			}
			$return[] = $configHostContainer;
		}
		// common options
		$configOptionsContainer = new htmlResponsiveRow();
		$configOptionsContainer->add(new htmlSubTitle(_('Options')));
		$configOptionsContainer->add(new htmlResponsiveSelect('posixAccount_pwdHash', getSupportedHashTypes(),
			['CRYPT-SHA512'], _("Password hash type"), 'pwdHash'));
		$configOptionsContainer->add(new htmlResponsiveInputTextarea('posixAccount_shells', implode("\r\n", $this->getShells()), 30, 4, _('Login shells'), 'loginShells'));
		$configOptionsContainer->add(new htmlResponsiveInputCheckbox('posixAccount_primaryGroupAsSecondary', false, _('Set primary group as memberUid'), 'primaryGroupAsSecondary'));
		if ($isWindows) {
			$configOptionsContainer->add(new htmlResponsiveInputCheckbox('posixAccount_noObjectClass', false, _('Do not add object class'), 'noObjectClass'));
		}
		$return[] = $configOptionsContainer;

		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function check_configOptions(array $typeIds, array &$options): array {
		$return = [];
		$ranges = [];
		foreach ($typeIds as $typeId) {
			// user settings
			if (getScopeFromTypeId($typeId) === 'user') {
				if ($options['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'range') {
					// min/maxUID are required, check if they are numeric
					if (!isset($options['posixAccount_' . $typeId . '_minUID'][0]) || !preg_match('/^\d+$/', $options['posixAccount_' . $typeId . '_minUID'][0])) {
						$return[] = $this->messages['minUID'][0];
					}
					if (!isset($options['posixAccount_' . $typeId . '_maxUID'][0]) || !preg_match('/^\d+$/', $options['posixAccount_' . $typeId . '_maxUID'][0])) {
						$return[] = $this->messages['maxUID'][0];
					}
					// minUID < maxUID
					if (isset($options['posixAccount_' . $typeId . '_minUID'][0])
						&& isset($options['posixAccount_' . $typeId . '_maxUID'][0])
						&& ($options['posixAccount_' . $typeId . '_minUID'][0] >= $options['posixAccount_' . $typeId . '_maxUID'][0])) {
						$return[] = $this->messages['cmp_UID'][0];
					}
					$ranges[] = [$options['posixAccount_' . $typeId . '_minUID'][0], $options['posixAccount_' . $typeId . '_maxUID'][0]];
				}
				elseif ($options['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'sambaPool') {
					if (!isset($options['posixAccount_' . $typeId . '_sambaIDPoolDNUsers'][0]) || !get_preg($options['posixAccount_' . $typeId . '_sambaIDPoolDNUsers'][0], 'dn')) {
						$return[] = $this->messages['sambaIDPoolDN'][0];
					}
				}
				elseif ($options['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'windowsDomain') {
					if (!isset($options['posixAccount_' . $typeId . '_windowsIDPoolDNUsers'][0]) || !get_preg($options['posixAccount_' . $typeId . '_windowsIDPoolDNUsers'][0], 'dn')) {
						$return[] = $this->messages['windowsIDPoolDN'][0];
					}
				}
			}
			// host settings
			if (getScopeFromTypeId($typeId) === 'host') {
				if ($options['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'range') {
					// min/maxUID are required, check if they are numeric
					if (!isset($options['posixAccount_' . $typeId . '_minMachine'][0]) || !preg_match('/^\d+$/', $options['posixAccount_' . $typeId . '_minMachine'][0])) {
						$return[] = $this->messages['minMachine'][0];
					}
					if (!isset($options['posixAccount_' . $typeId . '_maxMachine'][0]) || !preg_match('/^\d+$/', $options['posixAccount_' . $typeId . '_maxMachine'][0])) {
						$return[] = $this->messages['maxMachine'][0];
					}
					// minUID < maxUID
					if (isset($options['posixAccount_' . $typeId . '_minMachine'][0])
						&& isset($options['posixAccount_' . $typeId . '_maxMachine'][0])
						&& ($options['posixAccount_' . $typeId . '_minMachine'][0] >= $options['posixAccount_' . $typeId . '_maxMachine'][0])) {
						$return[] = $this->messages['cmp_Machine'][0];
					}
					$ranges[] = [$options['posixAccount_' . $typeId . '_minMachine'][0], $options['posixAccount_' . $typeId . '_maxMachine'][0]];
				}
				elseif ($options['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'sambaPool') {
					if (!isset($options['posixAccount_' . $typeId . '_sambaIDPoolDNHosts'][0]) || !get_preg($options['posixAccount_' . $typeId . '_sambaIDPoolDNHosts'][0], 'dn')) {
						$return[] = $this->messages['sambaIDPoolDN'][0];
					}
				}
				elseif ($options['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'windowsDomain') {
					if (!isset($options['posixAccount_' . $typeId . '_windowsIDPoolDNHosts'][0]) || !get_preg($options['posixAccount_' . $typeId . '_windowsIDPoolDNHosts'][0], 'dn')) {
						$return[] = $this->messages['windowsIDPoolDN'][0];
					}
				}
			}
		}
		// check if user and host ranges overlap
		foreach ($ranges as $range) {
			foreach ($ranges as $rangeToCompare) {
				// check if minimum is inside other range
				if (($rangeToCompare[0] > $range[0]) && ($rangeToCompare[0] < $range[1])) {
					$return[] = $this->messages['cmp_both'][0];
					break 2;
				}
				// check if maximum is inside other range
				if (($rangeToCompare[1] > $range[0]) && ($rangeToCompare[1] < $range[1])) {
					$return[] = $this->messages['cmp_both'][0];
					break 2;
				}
			}
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function get_uploadColumns(array $selectedModules, ConfiguredType $type): array {
		$typeId = $type->getId();
		$return = parent::get_uploadColumns($selectedModules, $type);
		if ($this->isPasswordManaged($typeId)) {
			$return[] = [
				'name' => 'posixAccount_password',
				'description' => _('Password'),
				'help' => 'userPassword',
				'example' => _('secret')
			];
			$return[] = [
				'name' => 'posixAccount_passwordDisabled',
				'description' => _('Lock password'),
				'help' => 'userPassword_lock',
				'example' => 'false',
				'values' => 'true, false',
				'default' => 'false'
			];
		}
		if (($this->get_scope() == 'user') && $this->manageCn($selectedModules)) {
			array_unshift($return, [
				'name' => 'posixAccount_cn',
				'description' => _('Common name'),
				'help' => 'cnUser',
				'example' => _('Steve Miller')
			]);
		}
		if (($this->get_scope() == 'host') && $this->manageCn($selectedModules)) {
			array_unshift($return, [
				'name' => 'posixAccount_cn',
				'description' => _('Common name'),
				'help' => 'cnHost',
				'example' => _('pc01$')
			]);
		}
		if (($this->get_scope() == 'user') && !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos')) {
			$return[] = [
				'name' => 'posixAccount_gecos',
				'description' => _('Gecos'),
				'help' => 'gecosUser',
				'example' => _('Steve Miller,Room 2.14,123-123-1234,123-123-1234')
			];
		}
		if (($this->get_scope() == 'host') && !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos')) {
			$return[] = [
				'name' => 'posixAccount_gecos',
				'description' => _('Gecos'),
				'help' => 'gecosHost',
				'example' => _('pc01,Room 2.34')
			];
		}
		return $return;
	}

	/**
	 * Fills empty user names after the personal data has been set by inetOrgPerson.
	 *
	 * @param array<int, string>[] $rows CSV rows
	 * @param int $column user name column
	 * @param array<string, string|string[]>[] $accounts partially built accounts
	 * @param array<string, string> $existingUsers user name => DN
	 * @param string $typeId account type
	 * @return array<int, string|int[]>[] error messages
	 */
	protected function generateUploadUserNames(array &$rows, int $column, array $accounts, array $existingUsers, string $typeId): array {
		$used = array_change_key_case($existingUsers);
		// A name entered in a later row must not be assigned to an earlier one.
		foreach ($rows as $i => $row) {
			$name = strtolower($row[$column]);
			if ($name === '') {
				continue;
			}
			if (isset($used[$name])) {
				return [['ERROR', _('Account %s:') . ' posixAccount_userName', _('User name already exists!'), [$i]]];
			}
			$used[$name] = true;
		}
		foreach ($rows as $i => $row) {
			if ($row[$column] !== '') {
				continue;
			}
			// The account editor stores even single-valued attributes as arrays.
			$attributes = [];
			foreach ($accounts[$i] as $key => $value) {
				$attributes[$key] = (array) $value;
			}
			$name = $this->getUserNameSuggestion($attributes, $typeId);
			while (isset($used[strtolower($name)])) {
				$name = $this->getNextUserName($name, []);
			}
			if (!get_preg($name, 'username') || in_array($name, ['.', '..'])) {
				return [['ERROR', _('Account %s:') . ' posixAccount_userName', _('Unable to generate a valid user name.'), [$i]]];
			}
			$rows[$i][$column] = $name;
			$used[strtolower($name)] = true;
		}
		return [];
	}

	/**
	 * {@inheritDoc}
	 */
	public function build_uploadAccounts(array $rawAccounts, array $ids, array &$partialAccounts, array $selectedModules, ConfiguredType &$type): array {
		$errors = [];
		$typeId = $type->getId();
		$pwdAttrName = $this->getPasswordAttrName($selectedModules);
		$homedirAttrName = $this->getHomedirAttrName($selectedModules);
		$homeDirectoryTemplate = null;
		$profileName = $_POST['homeDirectoryProfile'] ?? '';
		if (($this->get_scope() === 'user') && ($profileName !== '')) {
			try {
				$manager = new AccountProfilePersistenceManager();
				$profile = $manager->loadAccountProfile($typeId, $profileName, $_SESSION['config']->getName());
				$homeDirectoryTemplate = $profile['posixAccount_homeDirectory'][0] ?? '';
				if (!str_contains($homeDirectoryTemplate, '$user')) {
					return [['ERROR', _('Home directory'), _('The home directory in the account profile must contain $user.')]];
				}
			}
			catch (LAMException) {
				return [['ERROR', _('Unable to load profile!'), '']];
			}
		}
		$needAutoUID = [];
		// get list of existing users
		$existingUsers = $this->getUserNames($typeId);
		$originalNames = [];
		if (($this->get_scope() === 'user') && in_array('inetOrgPerson', $selectedModules)
				&& (($_POST['generateUserNames'] ?? '') === 'on')) {
			$originalNames = array_column($rawAccounts, $ids['posixAccount_userName']);
			$errors = $this->generateUploadUserNames($rawAccounts, $ids['posixAccount_userName'], $partialAccounts, $existingUsers, $typeId);
			if ($errors !== []) {
				return $errors;
			}
		}
		// get list of existing groups
		$groupList = $this->findGroups($selectedModules);
		$groupMap = [];
		for ($i = 0; $i < count($groupList); $i++) {
			$groupMap[$groupList[$i][1]] = $groupList[$i][0];
		}
		$existingGroups = array_keys($groupMap);
		// get list of existing group of names
		if (self::areGroupOfNamesActive()) {
			$gons = $this->findGroupOfNames();
			$gonList = [];
			foreach ($gons as $attr) {
				$gonList[] = $attr['cn'][0];
			}
		}
		$lamdaemonServers = $_SESSION['config']->getConfiguredScriptServers();
		// check input
		foreach ($rawAccounts as $i => $rawAccount) {
			if (!$this->skipObjectClass() && !in_array("posixAccount", $partialAccounts[$i]['objectClass'])) {
				$partialAccounts[$i]['objectClass'][] = "posixAccount";
			}
			// UID
			if ($rawAccount[$ids['posixAccount_uid']] == "") {
				// autoUID
				$needAutoUID[] = $i;
			}
			elseif (get_preg($rawAccount[$ids['posixAccount_uid']], 'digit')) {
				if (($this->get_scope() == 'user') && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'range')) {
					if (($rawAccount[$ids['posixAccount_uid']] > $this->moduleSettings['posixAccount_' . $typeId . '_minUID'][0]) &&
						($rawAccount[$ids['posixAccount_uid']] < $this->moduleSettings['posixAccount_' . $typeId . '_maxUID'][0])) {
						$partialAccounts[$i]['uidNumber'] = trim($rawAccount[$ids['posixAccount_uid']]);
					}
					else {
						$errMsg = $this->messages['uidNumber'][4];
						$errMsg[] = [$i];
						$errors[] = $errMsg;
					}
				}
				elseif (($this->get_scope() == 'host') && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'range')) {
					if (($rawAccount[$ids['posixAccount_uid']] > $this->moduleSettings['posixAccount_' . $typeId . '_minMachine'][0]) &&
						($rawAccount[$ids['posixAccount_uid']] < $this->moduleSettings['posixAccount_' . $typeId . '_maxMachine'][0])) {
						$partialAccounts[$i]['uidNumber'] = trim($rawAccount[$ids['posixAccount_uid']]);
					}
					else {
						$errMsg = $this->messages['uidNumber'][4];
						$errMsg[] = [$i];
						$errors[] = $errMsg;
					}
				}
			}
			else {
				$errMsg = $this->messages['uidNumber'][4];
				$errMsg[] = [$i];
				$errors[] = $errMsg;
			}
			// GID number
			if (get_preg($rawAccount[$ids['posixAccount_group']], 'digit')) {
				$partialAccounts[$i]['gidNumber'] = $rawAccount[$ids['posixAccount_group']];
			}
			if (get_preg($rawAccount[$ids['posixAccount_group']], 'groupname')) {
				$groupName = $rawAccount[$ids['posixAccount_group']];
				$gid = nuLL;
				if (isset($groupMap[$groupName])) {
					$gid = $groupMap[$groupName];
				}
				if (is_numeric($gid)) {
					$partialAccounts[$i]['gidNumber'] = $gid;
				}
				else {
					$errMsg = $this->messages['gidNumber'][0];
					$errMsg[] = [$i];
					$errors[] = $errMsg;
				}
			}
			else {
				$errMsg = $this->messages['gidNumber'][1];
				$errMsg[] = [$i];
				$errors[] = $errMsg;
			}
			// GECOS
			if (!$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidegecos')) {
				if (isset($ids['posixAccount_gecos']) && !empty($rawAccount[$ids['posixAccount_gecos']])) {
					if (get_preg($rawAccount[$ids['posixAccount_gecos']], 'gecos')) {
						$partialAccounts[$i]['gecos'] = $this->checkASCII($rawAccount[$ids['posixAccount_gecos']]);
					}
					else {
						$errMsg = $this->messages['gecos'][0];
						$errMsg[] = [$i];
						$errors[] = $errMsg;
					}
				}
				else {
					$gecos = "";
					if (($rawAccount[$ids['inetOrgPerson_firstName']] != "") && ($rawAccount[$ids['inetOrgPerson_lastName']] != "")) {
						$gecos = $rawAccount[$ids['inetOrgPerson_firstName']] . " " . $rawAccount[$ids['inetOrgPerson_lastName']];
						if (isset($ids['inetOrgPerson_telephone']) && !empty($rawAccount[$ids['inetOrgPerson_telephone']])) {
							$gecos = $gecos . ",," . $rawAccount[$ids['inetOrgPerson_telephone']];  // double "," because room is unknown
							if (!empty($rawAccount[$ids['inetOrgPerson_fax']])) {
								$gecos = $gecos . "," . $rawAccount[$ids['inetOrgPerson_fax']];
							}
						}
					}
					if (!empty($gecos)) {
						$partialAccounts[$i]['gecos'] = $this->checkASCII($gecos);
					}
				}
			}
			// user specific attributes
			if ($this->get_scope() == 'user') {
				// additional groups
				if ($rawAccount[$ids['posixAccount_additionalGroups']] != "") {
					$groups = explode(",", $rawAccount[$ids['posixAccount_additionalGroups']]);
					for ($g = 0; $g < count($groups); $g++) {
						if (!in_array($groups[$g], $existingGroups)) {
							$errors[] = ['ERROR', _('Unable to find group in LDAP.'), $groups[$g]];
						}
					}
				}
				// group of names
				if (self::areGroupOfNamesActive() && isset($ids['posixAccount_gon']) && ($rawAccount[$ids['posixAccount_gon']] != "")) {
					$groups = explode(",", $rawAccount[$ids['posixAccount_gon']]);
					for ($g = 0; $g < count($groups); $g++) {
						if (!in_array($groups[$g], $gonList)) {
							$errors[] = ['ERROR', _('Unable to find group in LDAP.'), $groups[$g]];
						}
					}
				}
				// user name
				if (array_key_exists($rawAccount[$ids['posixAccount_userName']], $existingUsers)) {
					$userName = $rawAccount[$ids['posixAccount_userName']];
					while (array_key_exists($userName, $existingUsers)) {
						$userName = $this->getNextUserName($userName, $selectedModules);
					}
					$errMsg = $this->messages['uid'][9];
					$errMsg[] = [$i, $userName, $rawAccount[$ids['posixAccount_userName']],
						htmlspecialchars($existingUsers[$rawAccount[$ids['posixAccount_userName']]])];
					$errors[] = $errMsg;
				}
				if (get_preg($rawAccount[$ids['posixAccount_userName']], 'username')) {
					$partialAccounts[$i]['uid'] = $rawAccount[$ids['posixAccount_userName']];
				}
				else {
					$errMsg = $this->messages['uid'][7];
					$errMsg[] = [$i];
					$errors[] = $errMsg;
				}
				// home directory
				$homeDirectory = isset($ids['posixAccount_homedir']) ? ($rawAccount[$ids['posixAccount_homedir']] ?? '') : '';
				$userName = $rawAccount[$ids['posixAccount_userName']];
				if (($homeDirectoryTemplate !== null) || ($homeDirectory === '') || (($originalNames[$i] ?? null) === '')) {
					$path = strtr($homeDirectoryTemplate ?? '/home/$user', [
						'$user' => $userName,
						'$group' => $rawAccount[$ids['posixAccount_group']]
					]);
					if (($homeDirectory !== '') && ($homeDirectory !== $path)) {
						$errors[] = ['ERROR', _('Account %s:') . ' posixAccount_homedir',
							_('The home directory does not match the expected path: %s'), [$i, htmlspecialchars($path)]];
					}
					$homeDirectory = $path;
				}
				if (get_preg($homeDirectory, 'homeDirectory')) {
					$partialAccounts[$i][$homedirAttrName] = $homeDirectory;
				}
				else {
					$errMsg = $this->messages['homeDirectory'][2];
					$errMsg[] = [$i];
					$errors[] = $errMsg;
				}
				// create home directory
				if (isset($ids['posixAccount_createHomeDir']) && !empty($rawAccount[$ids['posixAccount_createHomeDir']])) {
					$lamdaemonServerValid = false;
					foreach ($lamdaemonServers as $lamdaemonServer) {
						if ($lamdaemonServer->getServer() === $rawAccount[$ids['posixAccount_createHomeDir']]) {
							$lamdaemonServerValid = true;
							break;
						}
					}
					if (!$lamdaemonServerValid) {
						$errMsg = $this->messages['homeDirectory'][4];
						$errMsg[] = [$i];
						$errors[] = $errMsg;
					}
				}
				// login shell
				if ($rawAccount[$ids['posixAccount_shell']] == "") {
					$partialAccounts[$i]['loginShell'] = '/bin/bash';
				}
				elseif (in_array($rawAccount[$ids['posixAccount_shell']], $this->getShells())) {
					$partialAccounts[$i]['loginShell'] = $rawAccount[$ids['posixAccount_shell']];
				}
				else {
					$errMsg = $this->messages['shell'][0];
					$errMsg[] = [$i];
					$errors[] = $errMsg;
				}
				if ($this->isPasswordManaged($typeId)) {
					$pwd_enabled = true;
					// password enabled/disabled
					if ($rawAccount[$ids['posixAccount_passwordDisabled']] == "") {
						$pwd_enabled = true;
					}
					elseif (in_array($rawAccount[$ids['posixAccount_passwordDisabled']], ['true', 'false'])) {
						if ($rawAccount[$ids['posixAccount_passwordDisabled']] == 'true') {
							$pwd_enabled = false;
						}
					}
					else {
						$errMsg = $this->messages['passwordDisabled'][0];
						$errMsg[] = [$i];
						$errors[] = $errMsg;
					}
					// password
					// delay exop passwords
					if (!empty($this->moduleSettings['posixAccount_pwdHash'][0]) && ($this->moduleSettings['posixAccount_pwdHash'][0] === 'LDAP_EXOP')) {
						// changed in post action
					}
					// set SASL passwords
					elseif (!empty($this->moduleSettings['posixAccount_pwdHash'][0]) && ($this->moduleSettings['posixAccount_pwdHash'][0] === 'SASL')) {
						$partialAccounts[$i][$pwdAttrName] = '{SASL}' . $partialAccounts[$i]['uid'];
					}
					// set K5KEY password
					elseif (!empty($this->moduleSettings['posixAccount_pwdHash'][0]) && ($this->moduleSettings['posixAccount_pwdHash'][0] === 'K5KEY')) {
						$partialAccounts[$i][$pwdAttrName] = pwd_hash('x', true, $this->moduleSettings['posixAccount_pwdHash'][0]);
					}
					elseif ($rawAccount[$ids['posixAccount_password']] != "") {
						$strengthResult = checkPasswordStrength($rawAccount[$ids['posixAccount_password']], [$rawAccount[$ids['posixAccount_userName']]], []);
						if (!$strengthResult->isValid()) {
							$errors[] = ['ERROR', _('Account %s:') . ' posixAccount_password', $strengthResult->getTextMessage(), [$i]];
						}
						elseif (!get_preg($rawAccount[$ids['posixAccount_password']], 'password')) {
							$errMsg = $this->messages['userPassword'][4];
							$errMsg[2] = str_replace('%', '%%', $errMsg[2]); // double "%" because of later sprintf
							$errMsg[] = [$i];
							$errors[] = $errMsg;
						}
						else {
							$partialAccounts[$i][$pwdAttrName] = pwd_hash($rawAccount[$ids['posixAccount_password']], $pwd_enabled, $this->moduleSettings['posixAccount_pwdHash'][0]);
							// for custom scripts etc.
							$partialAccounts[$i]['INFO.userPasswordClearText'] = $rawAccount[$ids['posixAccount_password']];
						}
					}
				}
				// cn
				if ($this->manageCn($selectedModules)) {
					if ($rawAccount[$ids['posixAccount_cn']] != "") {
						if (get_preg($rawAccount[$ids['posixAccount_cn']], 'cn')) {
							$partialAccounts[$i]['cn'] = $rawAccount[$ids['posixAccount_cn']];
						}
						else {
							$errMsg = $this->messages['cn'][1];
							$errMsg[] = [$i];
							$errors[] = $errMsg;
						}
					}
					elseif ($partialAccounts[$i]['givenName']) {
						$partialAccounts[$i]['cn'] = $partialAccounts[$i]['givenName'] . " " . $partialAccounts[$i]['sn'];
					}
					elseif ($partialAccounts[$i]['sn']) {
						$partialAccounts[$i]['cn'] = $partialAccounts[$i]['sn'];
					}
					else {
						$partialAccounts[$i]['cn'] = $partialAccounts[$i]['uid'];
					}
				}
			}
			// host specific attributes
			elseif ($this->get_scope() == 'host') {
				// host name
				if (array_key_exists($rawAccount[$ids['posixAccount_hostName']], $existingUsers)) {
					$userName = $rawAccount[$ids['posixAccount_hostName']];
					while (array_key_exists($userName, $existingUsers)) {
						$userName = $this->getNextUserName($userName, $selectedModules);
					}
					$errMsg = $this->messages['uid'][10];
					$errMsg[] = [$i, $userName, $rawAccount[$ids['posixAccount_hostName']],
						htmlspecialchars($existingUsers[$rawAccount[$ids['posixAccount_hostName']]])];
					$errors[] = $errMsg;
				}
				if (get_preg($rawAccount[$ids['posixAccount_hostName']], 'hostname')) {
					$partialAccounts[$i]['uid'] = $rawAccount[$ids['posixAccount_hostName']];
					$partialAccounts[$i]['cn'] = $rawAccount[$ids['posixAccount_hostName']];
				}
				else {
					$errMsg = $this->messages['uid'][8];
					$errMsg[] = [$i];
					$errors[] = $errMsg;
				}
				// description
				if (isset($ids['posixAccount_description']) && isset($rawAccount[$ids['posixAccount_description']]) && ($rawAccount[$ids['posixAccount_description']] != '')) {
					$partialAccounts[$i]['description'] = $rawAccount[$ids['posixAccount_description']];
				}
				else {
					$partialAccounts[$i]['description'] = $rawAccount[$ids['posixAccount_hostName']];
				}
				$partialAccounts[$i][$homedirAttrName] = '/dev/null';
				$partialAccounts[$i]['loginShell'] = '/bin/false';
			}
		}
		// fill in autoUIDs
		if ($needAutoUID !== []) {
			$errorsTemp = [];
			$uids = $this->getNextUIDs(count($needAutoUID), $errorsTemp, $typeId);
			if (is_array($uids)) {
				foreach ($needAutoUID as $i => $index) {
					$partialAccounts[$index]['uidNumber'] = $uids[$i];
				}
			}
			else {
				$errors[] = $this->messages['uidNumber'][2];
			}
		}
		return $errors;
	}

	/**
	 * {@inheritDoc}
	 */
	public function doUploadPostActions(array &$data, array $ids, array $failed, array &$temp, array &$accounts,
										array $selectedModules, ConfiguredType $type): array {
		if (!checkIfWriteAccessIsAllowed($this->get_scope())) {
			die();
		}
		$homeDirAttr = $this->getHomedirAttrName($selectedModules);
		if ($this->get_scope() != 'user') {
			return [
				'status' => 'finished',
				'progress' => 100,
				'errors' => []
			];
		}
		// on first call generate list of ldap operations
		if (!isset($temp['counter'])) {
			$temp['groups'] = [];
			$temp['dn_gon'] = [];
			$temp['createHomes'] = [];
			$temp['exop'] = [];
			$temp['counter'] = 0;
			$col = $ids['posixAccount_additionalGroups'];
			// get list of existing groups
			$groupList = $this->findGroups($selectedModules);
			$groupMap = [];
			for ($i = 0; $i < count($groupList); $i++) {
				$groupMap[$groupList[$i][0]] = $groupList[$i][1];
			}
			// get list of existing group of names
			if (self::areGroupOfNamesActive()) {
				$gonList = $this->findGroupOfNames();
				$gonMap = [];
				foreach ($gonList as $dn => $attr) {
					$gonMap[$attr['cn'][0]] = $dn;
				}
			}
			foreach ($data as $i => $dataRow) {
				if (in_array($i, $failed)) {
					continue; // ignore failed accounts
				}
				$groups = [];
				if ($dataRow[$col] != "") {
					$groups = explode(",", $dataRow[$col]);
				}
				if (isset($this->moduleSettings['posixAccount_primaryGroupAsSecondary'][0])
					&& ($this->moduleSettings['posixAccount_primaryGroupAsSecondary'][0] === 'true')) {
					if (get_preg($dataRow[$ids['posixAccount_group']], 'digit')) {
						if (!in_array($groupMap[$dataRow[$ids['posixAccount_group']]], $groups)) {
							$groups[] = $groupMap[$dataRow[$ids['posixAccount_group']]];
						}
					}
					elseif (!in_array($groupMap[$dataRow[$ids['posixAccount_group']]], $groups)) {
						$groups[] = $dataRow[$ids['posixAccount_group']];
					}
				}
				for ($g = 0; $g < count($groups); $g++) {
					if (!in_array($groups[$g], $temp['groups'])) {
						$temp['groups'][] = $groups[$g];
					}
					$temp['members'][$groups[$g]][] = $dataRow[$ids['posixAccount_userName']];
				}
				if (self::areGroupOfNamesActive() && isset($ids['posixAccount_gon']) && ($dataRow[$ids['posixAccount_gon']] != "")) {
					$gons = explode(",", $dataRow[$ids['posixAccount_gon']]);
					$memberAttr = 'member';
					for ($g = 0; $g < count($gons); $g++) {
						if (in_array_ignore_case('groupOfUniqueNames', $gonList[$gonMap[$gons[$g]]]['objectclass'])) {
							$memberAttr = 'uniquemember';
						}
						$temp['dn_gon'][$gonMap[$gons[$g]]][$memberAttr][] = $accounts[$i]['dn'];
					}
				}
				if (isset($ids['posixAccount_createHomeDir']) && !empty($dataRow[$ids['posixAccount_createHomeDir']])) {
					$temp['createHomes'][] = $i;
				}
				if (!empty($this->moduleSettings['posixAccount_pwdHash'][0])
					&& ($this->moduleSettings['posixAccount_pwdHash'][0] === 'LDAP_EXOP')
					&& isset($ids['posixAccount_password'])
					&& !empty($dataRow[$ids['posixAccount_password']])) {
					$temp['exop'][] = [$accounts[$i]['dn'], $dataRow[$ids['posixAccount_password']]];
				}
			}
			$temp['dn_gon_keys'] = array_keys($temp['dn_gon']);
			return [
				'status' => 'inProgress',
				'progress' => 0,
				'errors' => []
			];
		}
		// get DNs of groups
		if (!isset($temp['dn'])) {
			$temp['dn'] = [];
			$ldapEntries = searchLDAPByAttribute('cn', '*', 'posixGroup', ['dn', 'cn'], ['group']);
			for ($i = 0; $i < count($ldapEntries); $i++) {
				$temp['dn'][$ldapEntries[$i]['cn'][0]] = $ldapEntries[$i]['dn'];
			}
			return [
				'status' => 'inProgress',
				'progress' => 0,
				'errors' => []
			];
		}
		// add users to groups
		if ($temp['counter'] < count($temp['groups'])) {
			if (isset($temp['dn'][$temp['groups'][$temp['counter']]])) {
				$memberUid = $temp['members'][$temp['groups'][$temp['counter']]];
				$dnToUpdate = $temp['dn'][$temp['groups'][$temp['counter']]];
				$groupAttrs = ldapGetDN($dnToUpdate, ['memberUID']);
				if (!empty($groupAttrs['memberuid'])) {
					// skip members that are already set
					$memberUid = array_delete($groupAttrs['memberuid'], $memberUid);
				}
				$errors = [];
				if (!empty($memberUid)) {
					$toAdd = ['memberUID' => $memberUid];
					$success = ldapAddAttributes($_SESSION['ldap']->server(), $dnToUpdate, $toAdd);
					if (!$success) {
						$errors[] = [
							"ERROR",
							_("LAM was unable to modify group memberships for group: %s"),
							getDefaultLDAPErrorString($_SESSION['ldap']->server()),
							[$temp['groups'][$temp['counter']]]
						];
					}
				}
				$temp['counter']++;
				return [
					'status' => 'inProgress',
					'progress' => ($temp['counter'] * 100) / (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']) + count($temp['exop'])),
					'errors' => $errors
				];
			}
			$temp['counter']++;
			return [
				'status' => 'inProgress',
				'progress' => ($temp['counter'] * 100) / (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']) + count($temp['exop'])),
				'errors' => [['ERROR', _('Unable to find group in LDAP.'), $temp['groups'][$temp['counter']]]]
			];
		}
		// create home directories
		if ($temp['counter'] < (count($temp['groups']) + count($temp['createHomes']))) {
			$pos = $temp['createHomes'][$temp['counter'] - count($temp['groups'])];
			try {
				$remote = new Remote();
				$remoteServer = $_SESSION['config']->getScriptServerByName($data[$pos][$ids['posixAccount_createHomeDir']]);
				$remote->connect($remoteServer);
				$result = self::createHomeDirectory($remote, $remoteServer, $data[$pos][$ids['posixAccount_userName']],
					$accounts[$pos][$homeDirAttr], $accounts[$pos]['uidNumber'], $accounts[$pos]['gidNumber'],
					$_SESSION['config']->get_scriptRights());
				$remote->disconnect();
				$errors = [];
				if (!empty($result)) {
					$parts = explode(",", $result);
					if (in_array($parts[0], ['ERROR', 'WARN'])) {
						$errors[] = $parts;
					}
				}
			}
			catch (LAMException $e) {
				$errors[] = ['ERROR', $e->getTitle(), $e->getMessage()];
			}
			$temp['counter']++;
			return [
				'status' => 'inProgress',
				'progress' => ($temp['counter'] * 100) / (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']) + count($temp['exop'])),
				'errors' => $errors
			];
		}
		// add users to group of names
		if ($temp['counter'] < (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']))) {
			$gonDn = $temp['dn_gon_keys'][$temp['counter'] - count($temp['groups']) - count($temp['createHomes'])];
			$gonAttrToAdd = $temp['dn_gon'][$gonDn];
			$gonAttrNames = array_keys($gonAttrToAdd);
			$gonAttrs = ldapGetDN($gonDn, $gonAttrNames);
			foreach ($gonAttrNames as $gonAttrName) {
				$gonAttrNameLower = strtolower($gonAttrName);
				if (!empty($gonAttrs[$gonAttrNameLower])) {
					$gonAttrToAdd[$gonAttrName] = array_delete($gonAttrs[$gonAttrNameLower], $gonAttrToAdd[$gonAttrName]);
				}
				if (empty($gonAttrToAdd[$gonAttrName])) {
					unset($gonAttrToAdd[$gonAttrName]);
				}
			}
			$errors = [];
			if (!empty($gonAttrToAdd)) {
				$success = ldapAddAttributes($_SESSION['ldap']->server(), $gonDn, $gonAttrToAdd);
				if (!$success) {
					$errors[] = [
						"ERROR",
						_("LAM was unable to modify group memberships for group: %s"),
						getDefaultLDAPErrorString($_SESSION['ldap']->server()),
						[$temp['groups'][$temp['counter']]]
					];
				}
			}
			$temp['counter']++;
			return [
				'status' => 'inProgress',
				'progress' => ($temp['counter'] * 100) / (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']) + count($temp['exop'])),
				'errors' => $errors
			];
		}
		// run password exop commands
		if ($temp['counter'] < (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']) + count($temp['exop']))) {
			$data = $temp['exop'][$temp['counter'] - count($temp['groups']) - count($temp['createHomes']) - count($temp['dn_gon'])];
			$dn = $data[0];
			$password = $data[1];
			$success = ldapChangePasswordExop($_SESSION['ldap']->server(), $dn, $password);
			$errors = [];
			if (!$success) {
				$errors[] = [
					"ERROR",
					_('Unable to set password'),
					$dn . '<br>' . getDefaultLDAPErrorString($_SESSION['ldap']->server()),
					[$temp['exop'][$temp['counter']]]
				];
			}
			$temp['counter']++;
			return [
				'status' => 'inProgress',
				'progress' => ($temp['counter'] * 100) / (count($temp['groups']) + count($temp['createHomes']) + count($temp['dn_gon']) + count($temp['exop'])),
				'errors' => $errors
			];
		}
		// all modifications are done
		return [
			'status' => 'finished',
			'progress' => 100,
			'errors' => []
		];
	}

	/**
	 * Returns one or more free UID numbers.
	 *
	 * @param integer $count Number of needed free UIDs.
	 * @param array<string|string[]>[] $errors list of error messages where errors can be added
	 * @param string $typeId type id (e.g. user)
	 * @return string[]|null null if no UIDs are free else an array of free UIDs.
	 */
	private function getNextUIDs($count, &$errors, $typeId): ?array {
		// check if UIDs should be taken from Samba pool entry
		if (($this->get_scope() == 'user') && isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers']) && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'sambaPool')) {
			return $this->getNextSambaPoolUIDs($count, $typeId);
		}
		if (($this->get_scope() == 'host') && isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts']) && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'sambaPool')) {
			return $this->getNextSambaPoolUIDs($count, $typeId);
		}
		// check if UIDs should be taken from domain info pool entry
		if (($this->get_scope() == 'user') && isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers']) && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'windowsDomain')) {
			return $this->getNextDomainInfoUIDs($count, $typeId);
		}
		if (($this->get_scope() == 'host') && isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts']) && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'windowsDomain')) {
			return $this->getNextDomainInfoUIDs($count, $typeId);
		}
		// check if a magic number should be used
		if (($this->get_scope() == 'user') && isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers']) && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorUsers'][0] == 'magicNumber')) {
			$return = [];
			for ($i = 0; $i < $count; $i++) {
				$return[] = $this->moduleSettings['posixAccount_' . $typeId . '_magicNumberUser'][0];
			}
			return $return;
		}
		if (($this->get_scope() == 'host') && isset($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts']) && ($this->moduleSettings['posixAccount_' . $typeId . '_uidGeneratorHosts'][0] == 'magicNumber')) {
			$return = [];
			for ($i = 0; $i < $count; $i++) {
				$return[] = $this->moduleSettings['posixAccount_' . $typeId . '_magicNumberHost'][0];
			}
			return $return;
		}
		$ret = [];
		if ($this->get_scope() == "user") {
			$minID = intval($this->moduleSettings['posixAccount_' . $typeId . '_minUID'][0]);
			$maxID = intval($this->moduleSettings['posixAccount_' . $typeId . '_maxUID'][0]);
		}
		else {
			$minID = intval($this->moduleSettings['posixAccount_' . $typeId . '_minMachine'][0]);
			$maxID = intval($this->moduleSettings['posixAccount_' . $typeId . '_maxMachine'][0]);
		}
		$uidList = $this->getUIDs($typeId);
		$uids = [];
		foreach ($uidList as $uid) {
			if (($uid <= $maxID) && ($uid >= $minID)) {
				$uids[] = $uid;
			}  // ignore UIDs > maxID and UIDs < minID
		}
		for ($i = 0; $i < $count; $i++) {
			if (count($uids) !== 0) {
				// there already are some uids
				// store highest id-number
				$id = $uids[count($uids) - 1];
				// Return minimum allowed id-number if all found id-numbers are too low
				if ($id < $minID) {
					$ret[] = $minID;
					$uids[] = $minID;
				}
				// return highest used id-number + 1 if it's still in valid range
				elseif ($id < $maxID) {
					$ret[] = $id + 1;
					$uids[] = $id + 1;
				}
				// find free numbers between existing ones
				else {
					$k = $minID;
					while (in_array($k, $uids)) {
						$k++;
					}
					if ($k > $maxID) {
						return null;
					}
					$ret[] = $k;
					$uids[] = $k;
					sort($uids, SORT_NUMERIC);
					// show warning message
					$errors[] = $this->messages['uidNumber'][2];
				}
			}
			else {
				// return minimum allowed id-number if no id-numbers are found
				$ret[] = $minID;
				$uids[] = $minID;
			}
		}
		return $ret;
	}

	/**
	 * Gets the free UID numbers from an Samba pool entry in LDAP.
	 *
	 * @param integer $count number of needed free UIDs.
	 * @param string $typeId type id (e.g. user)
	 * @return mixed null if no UIDs are free else an array of free UIDs
	 */
	private function getNextSambaPoolUIDs($count, $typeId) {
		if ($this->get_scope() == 'user') {
			$dn = $this->moduleSettings['posixAccount_' . $typeId . '_sambaIDPoolDNUsers'][0];
		}
		else {
			$dn = $this->moduleSettings['posixAccount_' . $typeId . '_sambaIDPoolDNHosts'][0];
		}
		$attrs = ldapGetDN($dn, ['uidNumber']);
		if (isset($attrs['uidnumber'][0]) && ($attrs['uidnumber'][0] != '')) {
			$newValue = intval($attrs['uidnumber'][0]) + $count;
			$ldapHandle = $_SESSION['ldap']->server();
			ldapModifyAttributes($ldapHandle, $dn, ['uidnumber' => [(string) $newValue]]);
			logNewMessage(LOG_DEBUG, 'Updated Samba ID pool ' . $dn . ' with UID number ' . $newValue . ' and LDAP code ' . ldap_errno($ldapHandle));
			if (ldap_errno($ldapHandle) !== 0) {
				logNewMessage(LOG_NOTICE, 'Updating Samba ID pool ' . $dn . ' with UID number ' . $newValue . ' failed. ' . ldap_error($ldapHandle));
				return null;
			}
			$result = [];
			for ($i = 0; $i < $count; $i++) {
				$result[] = intval($attrs['uidnumber'][0]) + $i;
			}
			return $result;
		}
		return null;
	}

	/**
	 * Gets the free UID numbers from a domain info entry in LDAP.
	 *
	 * @param integer $count number of needed free UIDs.
	 * @param string $typeId type id (e.g. user)
	 * @return mixed null if no UIDs are free else an array of free UIDs
	 */
	private function getNextDomainInfoUIDs($count, $typeId) {
		if ($this->get_scope() == 'user') {
			$dn = $this->moduleSettings['posixAccount_' . $typeId . '_windowsIDPoolDNUsers'][0];
		}
		else {
			$dn = $this->moduleSettings['posixAccount_' . $typeId . '_windowsIDPoolDNHosts'][0];
		}
		$attrs = ldapGetDN($dn, ['msSFU30MaxUidNumber']);
		if (!empty($attrs['mssfu30maxuidnumber'][0])) {
			$newValue = intval($attrs['mssfu30maxuidnumber'][0]) + $count;
			$ldapHandle = $_SESSION['ldap']->server();
			ldapModifyAttributes($ldapHandle, $dn, ['mssfu30maxuidnumber' => [(string) $newValue]]);
			logNewMessage(LOG_DEBUG, 'Updated domain info ' . $dn . ' with UID number ' . $newValue . ' and LDAP code ' . ldap_errno($ldapHandle));
			if (ldap_errno($ldapHandle) !== 0) {
				logNewMessage(LOG_NOTICE, 'Updating domain info ' . $dn . ' with UID number ' . $newValue . ' failed. ' . ldap_error($ldapHandle));
				return null;
			}
			$result = [];
			for ($i = 0; $i < $count; $i++) {
				$result[] = intval($attrs['mssfu30maxuidnumber'][0]) + $i;
			}
			return $result;
		}
		return null;
	}

	/**
	 * {@inheritDoc}
	 */
	public function getSelfServiceOptions(array $fields, array $attributes, bool $passwordChangeOnly, array $readOnlyFields): array {
		$return = [];
		if (in_array('password', $fields)) {
			$row = new htmlResponsiveRow();
			if (!empty($this->selfServiceSettings->moduleSettings['posixAccount_useOldPwd']) && ($this->selfServiceSettings->moduleSettings['posixAccount_useOldPwd'][0] == 'true')) {
				$pwd0 = new htmlResponsiveInputField(_('Old password'), 'posixAccount_passwordOld');
				$pwd0->setIsPassword(true);
				$row->add($pwd0);
			}
			$pwd1 = new htmlResponsiveInputField($this->getSelfServiceLabel('password', _('New password')), 'posixAccount_password');
			$pwd1->setIsPassword(true, true);
			$row->add($pwd1);
			$pwd2 = new htmlResponsiveInputField(_('Reenter password'), 'posixAccount_password2');
			$pwd2->setIsPassword(true);
			$pwd2->setSameValueFieldID('posixAccount_password');
			$row->add($pwd2);
			$return['password'] = $row;
		}
		if ($passwordChangeOnly) {
			return $return; // only password fields as long no LDAP content can be read
		}
		$this->addSimpleSelfServiceTextField($return, 'cn', _('Common name'), $fields, $attributes,
			$readOnlyFields, true);
		if (in_array('loginShell', $fields)) {
			$shelllist = $this->getShells(); // list of all valid shells
			$loginShell = '';
			if (isset($attributes['loginShell'][0])) {
				$loginShell = $attributes['loginShell'][0];
			}
			$loginShellField = new htmlSelect('posixAccount_loginShell', $shelllist, [$loginShell]);
			if (in_array('loginShell', $readOnlyFields)) {
				$loginShellField = new htmlOutputText($loginShell);
			}
			$row = new htmlResponsiveRow();
			$row->addLabel(new htmlOutputText($this->getSelfServiceLabel('loginShell', _('Login shell'))));
			$row->addField($loginShellField);
			$return['loginShell'] = $row;
		}
		if (in_array('unixgroups', $fields) && !empty($this->selfServiceSettings->moduleSettings['posixAccount_groupDn'][0])) {
			$groupDn = $this->selfServiceSettings->moduleSettings['posixAccount_groupDn'][0];
			$gidNumber = $attributes['gidNumber'][0];
			$userName = $attributes['uid'][0];
			if (!empty($userName)) {
				$filter = '(&(objectClass=posixGroup)(|(gidNumber=' . $gidNumber . ')(memberUid=' . $userName . ')))';
				$results = searchLDAP($groupDn, $filter, ['cn']);
				$groups = [];
				foreach ($results as $result) {
					$groups[] = $result['cn'][0];
				}
				$groups = array_unique($groups);
				natcasesort($groups);
				$row = new htmlResponsiveRow();
				$row->addLabel(new htmlOutputText($this->getSelfServiceLabel('unixgroups', _('Groups'))));
				$row->addField(new htmlOutputText(implode(', ', $groups)));
				$return['unixgroups'] = $row;
			}
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function checkSelfServiceOptions(array $fields, array $attributes, bool $passwordChangeOnly, array $readOnlyFields): array {
		$return = ['messages' => [], 'add' => [], 'del' => [], 'mod' => [], 'info' => []];
		if (in_array('password', $fields)
			&& (isset($_POST['posixAccount_password']) && ($_POST['posixAccount_password'] != ''))) {
			if ($_POST['posixAccount_password'] != $_POST['posixAccount_password2']) {
				$return['messages'][] = $this->messages['userPassword'][0];
			}
			elseif (!get_preg($_POST['posixAccount_password'], 'password')) {
				$return['messages'][] = $this->messages['userPassword'][1];
			}
			else {
				$userName = empty($attributes['uid'][0]) ? null : $attributes['uid'][0];
				$additionalAttrs = [];
				if (!empty($attributes['sn'][0])) {
					$additionalAttrs[] = $attributes['sn'][0];
				}
				if (!empty($attributes['givenName'][0])) {
					$additionalAttrs[] = $attributes['givenName'][0];
				}
				$pwdPolicyResult = checkPasswordStrength($_POST['posixAccount_password'], $userName, $additionalAttrs);
				if ($pwdPolicyResult->isValid()) {
					$passwordHash = $this->selfServiceSettings->moduleSettings['posixAccount_pwdHash'][0];
					if (empty($this->selfServiceSettings->moduleSettings['posixAccount_useOldPwd']) || ($this->selfServiceSettings->moduleSettings['posixAccount_useOldPwd'][0] != 'true')) {
						// set SASL password
						if (!empty($attributes['uid'][0]) && ($passwordHash === 'SASL')) {
							$return['mod']['userpassword'][0] = '{SASL}' . $attributes['uid'][0];
						}
						elseif ($passwordHash === 'LDAP_EXOP') {
							// no LDAP modify action, use ldap_exop_passwd
							$return['info']['userPasswordModify'][0] = 'exop';
						}
						// set other password hashes
						else {
							$return['mod']['userpassword'][0] = pwd_hash($_POST['posixAccount_password'], true, $passwordHash);
						}

					}
					else {
						$return['add']['userpassword'][0] = pwd_hash($_POST['posixAccount_password'], true, $passwordHash);
						$return['del']['userpassword'][0] = $_POST['posixAccount_passwordOld'];
					}
					$return['info']['userPasswordClearText'][0] = $_POST['posixAccount_password'];
					if (isset($attributes['shadowlastchange'][0])) {
						$return['mod']['shadowlastchange'][0] = intval(time() / 3600 / 24);
					}
					$_SESSION['selfService_clientPasswordNew'] = $_POST['posixAccount_password'];
				}
				else {
					$return['messages'][] = ['ERROR', $pwdPolicyResult->getTextMessage()];
				}
			}
		}
		// stop processing if only a password change is done
		if ($passwordChangeOnly) {
			return $return;
		}
		// sync from Windows password
		if (in_array('syncWindowsPassword', $fields) && !empty($_POST['windowsUser_unicodePwd'])) {
			$password = $_POST['windowsUser_unicodePwd'];
			$return['mod']['unixUserPassword'][0] = pwd_hash($password, true, $this->selfServiceSettings->moduleSettings['posixAccount_pwdHash'][0]);
			if (isset($attributes['shadowlastchange'][0])) {
				$return['mod']['shadowlastchange'][0] = intval(time() / 3600 / 24);
			}
		}
		// cn
		$this->checkSimpleSelfServiceTextField($return, 'cn', $attributes, $fields, $readOnlyFields,
			'cn', $this->messages['cn'][0], $this->messages['cn'][0]);
		// shell
		if (in_array('loginShell', $fields) && !in_array('loginShell', $readOnlyFields)) {
			$shelllist = $this->getShells(); // list of all valid shells
			if (in_array($_POST['posixAccount_loginShell'], $shelllist)) {
				$this->checkSimpleSelfServiceTextField($return, 'loginShell', $attributes, $fields,
					$readOnlyFields);
			}
		}
		return $return;
	}

	/**
	 * {@inheritDoc}
	 */
	public function postModifySelfService(bool $newAccount, array $attributes): bool {
		if (isset($attributes['INFO.userPasswordModify'][0])
			&& ($attributes['INFO.userPasswordModify'][0] === 'exop')) {
			$password = $attributes['INFO.userPasswordClearText'][0];
			$dn = $attributes['dn'][0];
			$success = ldapChangePasswordExop($_SESSION['ldapHandle']->getServer(), $dn, $password);
			if (!$success) {
				StatusMessage('ERROR', _('Unable to set password'), getExtendedLDAPErrorMessage($_SESSION['ldapHandle']->getServer()));
			}
			else {
				StatusMessage('INFO', _('Password changed.'));
			}
			return $success;
		}
		return true;
	}

	/**
	 * Returns if the module manages the password attribute.
	 *
	 * @param string $typeId account type id
	 * @return boolean manages password
	 */
	private function isPasswordManaged($typeId = null) {
		$typeId ??= $this->getAccountContainer()->get_type()->getId();
		return !$this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidepassword')
			&& (empty($this->moduleSettings['posixAccount_pwdHash'][0])
				|| ($this->moduleSettings['posixAccount_pwdHash'][0] !== 'SASL'));
	}

	/**
	 * {@inheritDoc}
	 */
	public function managesPasswordAttributes(): bool {
		return $this->isPasswordManaged();
	}

	/**
	 * {@inheritDoc}
	 */
	public function supportsForcePasswordChange(): bool {
		return false;
	}

	/**
	 * {@inheritDoc}
	 */
	public function passwordChangeRequested(string $password, array $modules, bool $forcePasswordChange): array {
		if (!in_array(static::class, $modules)) {
			return [];
		}
		$accountModules = $this->getAccountContainer()->get_type()->getModules();
		// check password strength
		$user = empty($this->attributes['uid'][0]) ? null : $this->attributes['uid'][0];
		$additionalAttrs = [];
		if ($this->getAccountContainer()->getAccountModule('inetOrgPerson') != null) {
			$attrs = $this->getAccountContainer()->getAccountModule('inetOrgPerson')->getAttributes();
			if (!empty($attrs['sn'][0])) {
				$additionalAttrs[] = $attrs['sn'][0];
			}
			if (!empty($attrs['givenName'][0])) {
				$additionalAttrs[] = $attrs['givenName'][0];
			}
		}
		$checkResult = checkPasswordStrength($password, $user, $additionalAttrs);
		if (!$checkResult->isValid()) {
			return [['ERROR', $checkResult->getTextMessage()]];
		}
		// set new password
		$this->clearTextPassword = $password;
		// set SASL password
		if (!empty($this->attributes['uid'][0]) && !empty($this->moduleSettings['posixAccount_pwdHash'][0])
			&& ($this->moduleSettings['posixAccount_pwdHash'][0] === 'SASL')) {
			$this->attributes[$this->getPasswordAttrName($accountModules)][0] = '{SASL}' . $this->attributes['uid'][0];
		}
		// delay on ldap_exop
		elseif (!empty($this->moduleSettings['posixAccount_pwdHash'][0]) && ($this->moduleSettings['posixAccount_pwdHash'][0] === 'LDAP_EXOP')) {
			logNewMessage(LOG_DEBUG, 'Setting password in post action, exop');
		}
		// set normal password
		else {
			$this->attributes[$this->getPasswordAttrName($accountModules)][0] = pwd_hash($password, true, $this->moduleSettings['posixAccount_pwdHash'][0]);
		}
		return [];
	}

	/**
	 * Returns the group ID of the given group.
	 *
	 * @param string $groupname group name
	 * @return string|null GID
	 */
	private function getGID($groupname): ?string {
		$results = searchLDAPByFilter('(&(|(objectclass=posixGroup)(objectClass=group))(cn=' . $groupname . '))', ['gidnumber'], ['group']);
		if ((count($results) > 0) && isset($results[0]['gidnumber'][0])) {
			return $results[0]['gidnumber'][0];
		}
		return null;
	}

	/**
	 * Returns the group name of the group with the given group ID.
	 *
	 * @param string $groupID group ID
	 * @return string|null group name
	 */
	private function getGroupName($groupID): ?string {
		$results = searchLDAPByFilter('(&(|(objectclass=posixGroup)(objectClass=group))(gidNumber=' . $groupID . '))', ['cn'], ['group']);
		if ((count($results) > 0) && isset($results[0]['cn'][0])) {
			return $results[0]['cn'][0];
		}
		return null;
	}

	/**
	 * Finds all existing LDAP groups.
	 *
	 * @param string[] $modules account modules
	 * @return string[][] groups array(array(gidnumber, cn), array(gidnumber, cn), ...)
	 */
	private function findGroups(&$modules) {
		if ($this->groupCache !== null) {
			return $this->groupCache;
		}
		$this->groupCache = [];
		$typeManager = new TypeManager();
		foreach ($typeManager->getConfiguredTypesForScope('group') as $type) {
			$filter = '(objectClass=posixGroup)';
			if ($this->isWindows($modules)) {
				$filter = '(&(objectClass=group)(gidNumber=*))';
			}
			$typeFilter = $type->getAdditionalLdapFilter();
			if (!empty($typeFilter)) {
				if (!str_starts_with($typeFilter, '(')) {
					$typeFilter = '(' . $typeFilter . ')';
				}
				$filter = '(&' . $filter . $typeFilter . ')';
			}
			$results = searchLDAP($type->getSuffix(), $filter, ['cn', 'gidnumber']);
			for ($i = 0; $i < count($results); $i++) {
				if (isset($results[$i]['cn'][0]) && isset($results[$i]['gidnumber'][0])) {
					$this->groupCache[] = [$results[$i]['gidnumber'][0], $results[$i]['cn'][0]];
				}
			}
		}
		return $this->groupCache;
	}

	/**
	 * Finds all existing LDAP group of names.
	 *
	 * @return array<string, array<string, string[]|string>> groups array(dn => array('cn' => array('groupName'), 'objectclass' => array('top', 'groupOfNames')))
	 */
	public function findGroupOfNames(): array {
		if ($this->gonCache !== null) {
			return $this->gonCache;
		}
		$return = [];
		$typeManager = new TypeManager();
		$types = $typeManager->getConfiguredTypesForScopes(['gon', 'group']);
		foreach ($types as $type) {
			$typeFilter = get_ldap_filter($type->getId());
			$results = searchLDAP($type->getSuffix(), $typeFilter, ['cn', 'dn', 'objectClass']);
			for ($i = 0; $i < count($results); $i++) {
				if ((in_array_ignore_case('groupOfNames', $results[$i]['objectclass'])
						|| in_array_ignore_case('groupOfMembers', $results[$i]['objectclass'])
						|| in_array_ignore_case('groupOfUniqueNames', $results[$i]['objectclass']))
					&& isset($results[$i]['cn'][0])) {
					$return[$results[$i]['dn']] = $results[$i];
				}
			}
		}
		$this->gonCache = $return;
		return $return;
	}

	/**
	 * Returns a list of existing UID numbers.
	 *
	 * @param string $typeId type id (e.g. user)
	 * @return string[] list of UID numbers
	 */
	private function getUIDs($typeId): array {
		if ($this->cachedUIDList !== null) {
			return $this->cachedUIDList;
		}
		$this->cachedUIDList = [];
		$attrs = ['uidNumber'];
		$filter = '(&(objectClass=posixAccount)(uidNumber=*))';
		if ($this->skipObjectClass()) {
			$filter = '(uidNumber=*)';
		}
		$typeManager = new TypeManager();
		$typesUser = $typeManager->getConfiguredTypesForScope('user');
		$typesHost = $typeManager->getConfiguredTypesForScope('host');
		$suffixes = [];
		if (!empty($typesUser)) {
			if (!empty($this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixUser'][0])) {
				$suffixes[] = $this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixUser'][0];
			}
			else {
				foreach ($typesUser as $type) {
					$suffixes[] = $type->getSuffix();
				}
			}
		}
		if (!empty($typesHost)) {
			if (!empty($this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixHost'][0])) {
				$suffixes[] = $this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixHost'][0];
			}
			else {
				foreach ($typesHost as $type) {
					$suffixes[] = $type->getSuffix();
				}
			}
		}
		$suffixes = array_unique($suffixes);
		foreach ($suffixes as $suffix) {
			$result = searchLDAP($suffix, $filter, $attrs);
			foreach ($result as $resultEntry) {
				$this->cachedUIDList[] = $resultEntry['uidnumber'][0];
			}
		}
		$this->cachedUIDList = array_values(array_unique($this->cachedUIDList));
		sort($this->cachedUIDList, SORT_NUMERIC);
		return $this->cachedUIDList;
	}

	/**
	 * Checks if the given user name already exists in LDAP.
	 *
	 * @param String $userName user name
	 * @param string $typeId type id (e.g. user)
	 * @return boolean true if already exists
	 */
	private function userNameExists($userName, $typeId) {
		return array_key_exists($userName, $this->getUserNames($typeId));
	}

	/**
	 * Returns a list of all user names in LDAP.
	 *
	 * @param string $typeId type id (e.g. user)
	 * @return array<string, string> user name => DN
	 */
	private function getUserNames($typeId): array {
		if ($this->cachedUserNameList !== null) {
			return $this->cachedUserNameList;
		}
		$this->cachedUserNameList = [];
		$attrs = ['uid'];
		$filter = '(&(objectClass=posixAccount)(uid=*))';
		if ($this->skipObjectClass()) {
			$filter = '(uid=*)';
		}
		$typeManager = new TypeManager();
		$typesUser = $typeManager->getConfiguredTypesForScope('user');
		$typesHost = $typeManager->getConfiguredTypesForScope('host');
		$suffixes = [];
		if (!empty($typesUser)) {
			if (!empty($this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixUser'][0])) {
				$suffixes[] = $this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixUser'][0];
			}
			else {
				foreach ($typesUser as $type) {
					$suffixes[] = $type->getSuffix();
				}
			}
		}
		if (!empty($typesHost)) {
			if (!empty($this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixHost'][0])) {
				$suffixes[] = $this->moduleSettings['posixAccount_' . $typeId . '_uidCheckSuffixHost'][0];
			}
			else {
				foreach ($typesHost as $type) {
					$suffixes[] = $type->getSuffix();
				}
			}
		}
		$suffixes = array_unique($suffixes);
		foreach ($suffixes as $suffix) {
			$result = searchLDAP($suffix, $filter, $attrs);
			foreach ($result as $resultEntry) {
				$this->cachedUserNameList[$resultEntry['uid'][0]] = $resultEntry['dn'];
			}
		}
		return $this->cachedUserNameList;
	}

	/**
	 * Returns if LAM manages group of names entries.
	 *
	 * @return bool group of names are active
	 */
	public static function areGroupOfNamesActive(): bool {
		if (!isset($_SESSION['config'])) {
			return false;
		}
		$typeManager = new TypeManager();
		$types = $typeManager->getConfiguredTypesForScopes(['group', 'gon']);
		foreach ($types as $type) {
			$modules = $type->getModules();
			if (in_array('groupOfNames', $modules)
				|| in_array('groupOfMembers', $modules)
				|| in_array('groupOfUniqueNames', $modules)) {
				return true;
			}
		}
		return false;
	}

	/**
	 * Returns a suggestion for the user name.
	 * By default this will be the first character of the first name plus the last name.
	 *
	 * @param array<string, string[]|string> $attrs LDAP attributes
	 * @param string $typeId type id (e.g. user)
	 * @return string user name
	 */
	protected function getUserNameSuggestion($attrs, $typeId): string {
		$attributes = array_change_key_case($attrs);
		$format = '@givenname@%sn%';
		if (isset($this->moduleSettings['posixAccount_' . $typeId . '_userNameSuggestion'][0])) {
			$format = strtolower($this->moduleSettings['posixAccount_' . $typeId . '_userNameSuggestion'][0]);
		}
		// search for @key@ wildcards in format string and replace with first character of attribute
		$wildcards = [];
		if (preg_match_all('/@([a-zA-Z_-])+@/', $format, $wildcards) > 0) {
			for ($i = 0; $i < count($wildcards[0]); $i++) {
				$wc = substr($wildcards[0][$i], 1, strlen($wildcards[0][$i]) - 2);
				$value = '';
				if (!empty($attributes[$wc][0])) {
					$value = $this->cleanSuggestionPart($attributes[$wc][0][0]);
				}
				$format = str_replace('@' . $wc . '@', $value, $format);
			}
		}
		// search for %key% wildcards in format string and replace with attribute
		$wildcards = [];
		if (preg_match_all('/%([a-zA-Z_-])+%/', $format, $wildcards) > 0) {
			for ($i = 0; $i < count($wildcards[0]); $i++) {
				$wc = substr($wildcards[0][$i], 1, strlen($wildcards[0][$i]) - 2);
				$value = '';
				if (isset($attributes[$wc][0])) {
					$value = $this->cleanSuggestionPart($attributes[$wc][0]);
				}
				$format = str_replace('%' . $wc . '%', $value, $format);
			}
		}
		return $format;
	}

	/**
	 * Cleans a string that is injected in user name suggestion.
	 *
	 * @param string $part injected part
	 * @return string cleaned by removing umlauts, spaces, dashes and underscores
	 */
	private function cleanSuggestionPart($part): string {
		$result = str_replace(array_keys($this->umlautReplacements), array_values($this->umlautReplacements), strtolower($part));
		return str_replace([' ', '_', '-'], ['', '', ''], $result);
	}

	/**
	 * Returns if this account can be locked.
	 * This is the case if a hashed password is set ("{" at the beginning).
	 *
	 * @param string[] $modules account modules
	 * @return bool lockable
	 */
	public function isLockable(&$modules): bool {
		return isset($this->attributes[$this->getPasswordAttrName($modules)][0])
			&& pwd_is_lockable($this->attributes[$this->getPasswordAttrName($modules)][0]);
	}

	/**
	 * Returns if the Unix part of the current account is locked.
	 *
	 * @param string[] $modules account modules
	 * @param array<string, string[]|string>|null $attributes LDAP attribute data
	 * @return bool password is locked
	 */
	public function isLocked($modules, ?array $attributes = null): bool {
		$attributes ??= array_change_key_case($this->attributes);
		$passwordAttribute = strtolower($this->getPasswordAttrName($modules));
		return isset($attributes[$passwordAttribute][0])
			&& !pwd_is_enabled($attributes[$passwordAttribute][0]);
	}

	/**
	 * Locks the user password of this account.
	 *
	 * @param string[] $modules account modules
	 */
	public function lock(&$modules): void {
		$pwdAttrName = $this->getPasswordAttrName($modules);
		if (isset($this->attributes[$pwdAttrName][0])) {
			$this->attributes[$pwdAttrName][0] = pwd_disable($this->attributes[$pwdAttrName][0]);
		}
	}

	/**
	 * Unlocks the user password of this account.
	 *
	 * @param string[] $modules account modules
	 */
	public function unlock(&$modules): void {
		$pwdAttrName = $this->getPasswordAttrName($modules);
		if (isset($this->attributes[$pwdAttrName][0])) {
			$this->attributes[$pwdAttrName][0] = pwd_enable($this->attributes[$pwdAttrName][0]);
		}
	}

	/**
	 * Removes all Unix group memberships from this user.
	 */
	public function removeFromUnixGroups(): void {
		$this->groups = [];
	}

	/**
	 * Removes all group of names memberships from this user.
	 */
	public function removeFromGONGroups(): void {
		$this->gonList = [];
	}

	/**
	 * Returns the next possible user name based on the given one.
	 * If the user name does not end with a number then a "2" is added.
	 * User names with numbers at the end are simply increased by one.
	 * <br>
	 * <br>Attention: This user name might still be in use. This needs to be checked separately.
	 *
	 * @param String $userName user name
	 * @param string[] $moduleNames list of account module names
	 * @return String new user name
	 */
	protected function getNextUserName($userName, $moduleNames) {
		if ($this->get_scope() == 'host' && in_array('sambaSamAccount', $moduleNames)) {
			$userName = substr($userName, 0, -1);
		}
		// get last character of username
		$lastchar = substr($userName, strlen($userName) - 1, 1);
		$suffix = '';
		if (($this->get_scope() == 'host') && in_array('sambaSamAccount', $moduleNames)) {
			$suffix = '$';
		}
		// Last character is no number
		if (!preg_match('/^(\d)+$/', $lastchar)) {
			// Last character is no number. Therefore we only have to add "2" to it.
			return $userName . '2' . $suffix;
		}
		/* Last character is a number -> we have to increase the number until we've
		* found a groupname with trailing number which is not in use.
		*
		* $i will show us were we have to split groupname so we get a part
		* with the groupname and a part with the trailing number
		*/
		$i = strlen($userName) - 1;
		$mark = false;
		// Set $i to the last character which is a number in $account_new->general_username
		while (!$mark && ($i >= 0)) {
			if (preg_match('/^(\d)+$/', substr($userName, $i, strlen($userName) - $i))) {
				$i--;
			}
			else {
				$mark = true;
			}
		}
		// increase last number with one
		$firstchars = substr($userName, 0, $i + 1);
		$lastchars = substr($userName, $i + 1, strlen($userName) - $i);
		// Put username together
		return $firstchars . (intval($lastchars) + 1) . $suffix;
	}

	/**
	 * Returns the list of possible login shells.
	 *
	 * @return string[] login shells
	 */
	private function getShells() {
		// self-service
		if (!isLoggedIn() && ($this->selfServiceSettings !== null)
			&& isset($this->selfServiceSettings->moduleSettings['posixAccount_shells'])
			&& (count($this->selfServiceSettings->moduleSettings['posixAccount_shells'])) > 0) {
			return $this->selfServiceSettings->moduleSettings['posixAccount_shells'];
		}
		// server profile
		if (($this->selfServiceSettings === null) && ($this->moduleSettings !== null)
			&& isset($this->moduleSettings['posixAccount_shells'])
			&& (count($this->moduleSettings['posixAccount_shells'])) > 0) {
			return $this->moduleSettings['posixAccount_shells'];
		}
		// fall back to default
		return [
			'/bin/bash',
			'/bin/csh',
			'/bin/dash',
			'/bin/false',
			'/bin/ksh',
			'/bin/sh'
		];
	}

	/**
	 * Returns if the cn attribute should be managed.
	 * If Windows modules are active then cn will not be managed.
	 *
	 * @param string[] $modules account modules
	 * @return bool manage cn attribute
	 */
	private function manageCn($modules): bool {
		return !$this->isWindows($modules);
	}

	/**
	 * Returns if the Unix part can be added and removed.
	 *
	 * @param string[] $modules account modules
	 * @return bool is optional
	 */
	private function isOptional($modules): bool {
		return !$this->manageCn($modules);
	}

	/**
	 * Returns if the Windows module is active.
	 *
	 * @param string[] $modules account modules
	 * @return bool is Windows
	 */
	private function isWindows($modules): bool {
		return in_array('windowsUser', $modules);
	}

	/**
	 * Returns if the PPolicy module is active.
	 *
	 * @param string[] $modules account modules
	 * @return bool is PPolicy enabled
	 */
	private function hasPPolicy($modules): bool {
		return in_array('ppolicyUser', $modules);
	}

	/**
	 * Returns the password attribute.
	 * Usually, this is userPassword. If Windows modules are active this is unixUserPassword.
	 *
	 * @param string[] $modules account modules
	 * @return string attribute name
	 */
	private function getPasswordAttrName($modules): string {
		if ($this->isWindows($modules)) {
			return 'unixUserPassword';
		}
		return 'userpassword';
	}

	/**
	 * Returns the home directory attribute.
	 * Usually, this is homeDirectory. If Windows modules are active this is unixHomeDirectory.
	 *
	 * @param string[] $modules account modules
	 * @return string attribute name
	 */
	private function getHomedirAttrName($modules): string {
		if ($this->isWindows($modules)) {
			return 'unixHomeDirectory';
		}
		return 'homeDirectory';
	}

	/**
	 * Syncs the group of names with groups.
	 */
	private function syncGonToGroups(): void {
		$this->groups = [];
		$allGons = $this->findGroupOfNames();
		foreach ($this->gonList as $dn) {
			if (!isset($allGons[$dn])) {
				continue;
			}
			$gon = $this->gonCache[$dn];
			if (in_array_ignore_case('posixGroup', $gon['objectclass']) && !empty($gon['cn'])) {
				$this->groups[] = $gon['cn'][0];
			}
		}
	}

	/**
	 * Returns if the object class should not be added.
	 *
	 * @return bool do not add
	 */
	private function skipObjectClass(): bool {
		return $this->isBooleanConfigOptionSet('posixAccount_noObjectClass');
	}

	/**
	 * {@inheritdoc}
	 */
	public function getWildCardReplacements(): array {
		$replacements = [];
		// user name
		if (!empty($_POST['uid'])) {
			$replacements['user'] = $_POST['uid'];
		}
		elseif (!empty($this->attributes['uid'][0])) {
			$replacements['user'] = $this->attributes['uid'][0];
		}
		// group name
		if (!empty($_POST['gidNumber']) && ($_POST['gidNumber'] !== self::CREATE_GROUP_WITH_SAME_NAME)) {
			$replacements['group'] = $this->getGroupName($_POST['gidNumber']);
		}
		elseif (isset($this->attributes['gidNumber'][0])
			&& ($this->attributes['gidNumber'][0] === self::CREATE_GROUP_WITH_SAME_NAME)) {
			if (isset($replacements['user'])) {
				$replacements['group'] = $replacements['user'];
			}
		}
		elseif (!empty($this->attributes['gidNumber'][0])) {
			$replacements['group'] = $this->getGroupName($this->attributes['gidNumber'][0]);
		}
		return $replacements;
	}

	/**
	 * Returns the current group names.
	 *
	 * @return string[] group names
	 */
	public function getGroups() {
		return $this->groups;
	}

	/**
	 * Returns the list of group of names where this user is member.
	 *
	 * @return string[] list of DNs
	 */
	public function getGroupOfNames() {
		return $this->gonList;
	}

	/**
	 * @inheritDoc
	 */
	public function supportsPasswordQuickChangePage(): bool {
		return true;
	}

	/**
	 * @inheritDoc
	 */
	public function addPasswordQuickChangeAccountDetails(htmlResponsiveRow $row): void {
		if (!empty($this->attributes['uid'][0])) {
			$row->addLabel(new htmlOutputText(_('User name')));
			$row->addField(new htmlOutputText($this->attributes['uid'][0]));
		}
	}

	/**
	 * @inheritDoc
	 */
	public function getPasswordQuickChangeOptions(bool $forcePasswordChangeByDefault): array {
		if (!in_array_ignore_case('posixAccount', $this->attributes['objectClass'])) {
			return [];
		}
		$typeId = $this->getAccountContainer()->get_type()->getId();
		if ($this->isBooleanConfigOptionSet('posixAccount_' . $typeId . '_hidepassword')
			|| (!empty($this->moduleSettings['posixAccount_pwdHash'][0])
				&& ($this->moduleSettings['posixAccount_pwdHash'][0] === 'SASL'))) {
			return [];
		}
		return [
			new PasswordQuickChangeOption('updateUnixPwd', _('Change Unix password'))
		];
	}

	/**
	 * @inheritDoc
	 */
	public function getPasswordQuickChangeChanges(string $password): array {
		if (!in_array_ignore_case('posixAccount', $this->attributes['objectClass'])) {
			return [];
		}
		$attrs = [];
		if (isset($_POST['updateUnixPwd'])) {
			$hashType = $this->moduleSettings['posixAccount_pwdHash'][0];
			if ($hashType === 'LDAP_EXOP') {
				$this->clearTextPassword = $password;
			}
			else {
				$attrs['userpassword'][0] = pwd_hash($password, true, $hashType);
			}
		}
		return $attrs;
	}

	/**
	 * @inheritDoc
	 */
	public function getPasswordQuickChangePasswordStrengthUserName(): ?string {
		return $this->attributes['uid'][0] ?? null;
	}

	/**
	 * @inheritDoc
	 */
	public function getPasswordQuickChangePasswordStrengthAttributes(): array {
		return [];
	}

	/**
	 * @inheritDoc
	 */
	public function getPasswordQuickChangeIsPasswordInHistory(string $password): bool {
		return false;
	}

	/**
	 * @inheritDoc
	 */
	public function getAccountStatusDetails(ConfiguredType $type, ?array &$attributes): array {
		if (!$this->isPasswordManaged($type->getId())) {
			return [];
		}
		$attributes ??= $this->attributes;
		$details = [];
		if (self::isLocked($type->getModules(), $attributes)) {
			if ($this->isWindows($type->getModules())) {
				$details[] = AccountStatusDetails::newPartiallyLocked(_('Unix'), self::STATUS_PASSWORD_LOCKED);
			}
			else {
				$details[] = AccountStatusDetails::newLocked(_('Unix'), self::STATUS_PASSWORD_LOCKED);
			}
		}
		return $details;
	}

	/**
	 * @inheritDoc
	 */
	public function getAccountStatusRequiredAttributes(ConfiguredType $type): array {
		if (!$this->isPasswordManaged($type->getId())) {
			return [];
		}
		return [$this->getPasswordAttrName($type->getModules()), 'uid'];
	}

	/**
	 * @inheritDoc
	 */
	public function getAccountStatusPossibleLockOptions(ConfiguredType $type, ?array &$attributes): array {
		if (!$this->isPasswordManaged($type->getId())) {
			return [];
		}
		$attributes ??= $this->attributes;
		$options = [];
		$attributeName = $this->getPasswordAttrName($type->getModules());
		if (!self::isLocked($type->getModules(), $attributes) && isset($attributes[$attributeName][0]) && pwd_is_lockable($attributes[$attributeName][0])) {
			if ($this->hasPPolicy($type->getModules())) {
				$options[] = AccountStatusDetails::newPartiallyLocked(_('Unix'), self::STATUS_PASSWORD_LOCKED);
			}
			else {
				$options[] = AccountStatusDetails::newLocked(_('Unix'), self::STATUS_PASSWORD_LOCKED);
			}
			if (isset($attributes['uid'][0])) {
				$options[] = AccountStatusDetails::newPartiallyLocked(_('Remove from all Unix groups'), self::STATUS_REMOVE_UNIX_GROUPS);
			}
			if (self::areGroupOfNamesActive()) {
				$options[] = AccountStatusDetails::newPartiallyLocked(_('Remove from all group of (unique) names'), self::STATUS_REMOVE_GON_GROUPS);
			}
		}
		return $options;
	}

	/**
	 * @inheritDoc
	 */
	public function accountStatusPerformLock(ConfiguredType $type, ?array &$attributes, array $lockIds): void {
		if ($attributes === null) {
			$attributes = &$this->attributes;
		}
		$attributeName = $this->getPasswordAttrName($type->getModules());
		if (in_array(self::STATUS_PASSWORD_LOCKED, $lockIds)) {
			$attributes[$attributeName][0] = pwd_disable($attributes[$attributeName][0]);
		}
		if (in_array(self::STATUS_REMOVE_UNIX_GROUPS, $lockIds)) {
			if ($this->attributes === null) {
				$this->clearPosixGroupMemberships($attributes);
			}
			else {
				$this->removeFromUnixGroups();
			}
		}
		if (in_array(self::STATUS_REMOVE_GON_GROUPS, $lockIds)) {
			if ($this->attributes === null) {
				$this->clearGroupOfNamesMemberships($attributes);
			}
			else {
				$this->removeFromGONGroups();
			}
		}
	}

	/**
	 * Clears the group of names memberships of the user.
	 *
	 * @param array<string, string[]|string> $attributes LDAP attributes
	 * @throws LAMException error during group modify
	 */
	private function clearGroupOfNamesMemberships(array $attributes): void {
		$searchAttrs = ['member', 'uniquemember', 'owner'];
		foreach ($searchAttrs as $searchAttr) {
			$groups = searchLDAPByAttribute($searchAttr, $attributes['dn'], null, ['dn'], ['gon', 'group']);
			foreach ($groups as $group) {
				logNewMessage(LOG_DEBUG, 'Removing ' . $attributes['dn'] . ' from ' . $group['dn'] . ' (' . $searchAttr . ')');
				$attributesToDelete = [$searchAttr => [$attributes['dn']]];
				$success = ldapDeleteAttributes($_SESSION['ldap']->server(), $group['dn'], $attributesToDelete);
				if (!$success) {
					$ldapError = getDefaultLDAPErrorString($_SESSION['ldap']->server());
					logNewMessage(LOG_ERR, 'Unable to delete attributes of DN: ' . $group['dn'] . ' (' . $ldapError . ').');
					logNewMessage(LOG_DEBUG, print_r($attributesToDelete, true));
					throw new LAMException(sprintf(_('Was unable to modify attributes of DN: %s.'), $group['dn']), $ldapError);
				}
			}
		}
	}

	/**
	 * Clears the posix group memberships of the user.
	 *
	 * @param array<string, string[]|string> $attributes LDAP attributes
	 * @throws LAMException error during group modify
	 */
	private function clearPosixGroupMemberships(array $attributes): void {
		$searchAttr = 'memberuid';
		$uid = $attributes['uid'][0];
		$groups = searchLDAPByAttribute($searchAttr, $uid, null, ['dn'], ['group']);
		foreach ($groups as $group) {
			logNewMessage(LOG_DEBUG, 'Removing ' . $uid . ' from ' . $group['dn'] . ' (' . $searchAttr . ')');
			$attributesToDelete = [$searchAttr => [$uid]];
			$success = ldapDeleteAttributes($_SESSION['ldap']->server(), $group['dn'], $attributesToDelete);
			if (!$success) {
				$ldapError = getDefaultLDAPErrorString($_SESSION['ldap']->server());
				logNewMessage(LOG_ERR, 'Unable to delete attributes of DN: ' . $group['dn'] . ' (' . $ldapError . ').');
				logNewMessage(LOG_DEBUG, print_r($attributesToDelete, true));
				throw new LAMException(sprintf(_('Was unable to modify attributes of DN: %s.'), $group['dn']), $ldapError);
			}
		}
	}

	/**
	 * @inheritDoc
	 */
	public function accountStatusPerformUnlock(ConfiguredType $type, ?array &$attributes, array $lockIds): void {
		if ($attributes === null) {
			$attributes = &$this->attributes;
		}
		$attributeName = $this->getPasswordAttrName($type->getModules());
		if (in_array(self::STATUS_PASSWORD_LOCKED, $lockIds)) {
			$attributes[$attributeName][0] = pwd_enable($attributes[$attributeName][0]);
		}
	}

	/**
	 * @inheritDoc
	 */
	public function getListAttributeDescriptions(ConfiguredType $type): array {
		return [
			'uid' => _('User name'),
			'cn' => _('Common name'),
			'gecos' => _('Gecos'),
			'uidnumber' => _('UID number'),
			'gidnumber' => _('GID number'),
			'homedirectory' => _('Home directory'),
			'loginshell' => _('Login shell'),
		];
	}

}
