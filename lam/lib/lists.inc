<?php

use LAM\PDF\PdfStructurePersistenceManager;
use LAM\TYPES\ConfiguredType;
use function LAM\PDF\createModulePDF;
use function LAM\PDF\getPdfFonts;

/*

  This code is part of LDAP Account Manager (http://www.ldap-account-manager.org/)
  Copyright (C) 2003 - 2026  Roland Gruber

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
 * This file includes functions to manage the list views.
 *
 * @package lists
 * @author Roland Gruber
 */

/** Used to get type information. */
include_once __DIR__ . "/types.inc";
/** Used to get PDF information. */
include_once __DIR__ . "/pdfstruct.inc";
/** Used to create PDF files. */
include_once __DIR__ . "/pdf.inc";


/**
 * Generates the list view.
 *
 * @package lists
 * @author Roland Gruber
 *
 */
class lamList {

	/** ID for config option to show account status */
	private const string ACCOUNT_STATUS_OPTION_NAME = "LU_AS";

	/** virtual attribute name for account status column */
	private const string ATTR_ACCOUNT_STATUS = 'lam_virtual_account_status';

	/** filter value for expired accounts */
	private const int FILTER_EXPIRED = 1;
	/** filter value for locked accounts */
	private const int FILTER_LOCKED = 2;
	/** filter value for partially locked accounts */
	private const int FILTER_SEMILOCKED = 3;
	/** filter value for unlocked accounts */
	private const int FILTER_UNLOCKED = 4;

	/** ID for list size config option */
	private const string LIST_SIZE_OPTION_NAME = "L_SIZE";

	/** prefix for virtual (non-LDAP) attributes */
	private const string VIRTUAL_ATTRIBUTE_PREFIX = 'lam_virtual_';

	/** Controls if the account status is shown */
	protected bool $showAccountStatus = false;

	/** Account type */
	protected ConfiguredType $type;

	/** current page number */
	protected int $page = 1;

	/** @var string[] $attrArray list of LDAP attributes */
	protected array $attrArray = [];

	/** @var string[] $descArray list of attribute descriptions */
	protected array $descArray = [];

	/** maximum count of entries per page */
	protected int $maxPageEntries = 30;

	/** sort column name */
	protected ?string $sortColumn = null;

	/** sort direction: 1 for ascending, -1 for descending */
	protected int $sortDirection = 1;

	/** LDAP suffix */
	protected ?string $suffix = null;

	/** refresh page switch */
	protected bool $refresh = true;

	/** @var int[] $entries entries to show */
	protected array $entries = [];

	/** @var array<int, array<string, string[]|string>> $ldapEntries entries from LDAP */
	protected array $ldapEntries = [];

	/** @var array<int, int> $sortMapping sort mapping for entries array(original index => sorted index) */
	protected array $sortMapping = [];

	/** @var array<string, string> $filters list of filters (attribute name => filter input) */
	protected array $filters = [];

	/** @var string[] $possibleSuffixes list of possible LDAP suffixes(organizational units) */
	protected array $possibleSuffixes = [];

	/** @var array<string, string> $labels list of account specific labels */
	protected array $labels;

	/** @var lamListOption[] $configOptions configuration options */
	private array $configOptions;

	/** defines if the server side filter changed */
	protected bool $serverSideFilterChanged = false;

	/**
	 * @var bool supports the quick change
	 */
	private bool $supportsPasswordQuickChange;

	/**
	 * List of attributes to filter on server side.
	 *
	 * @var string[]
	 */
	protected array $serverSideFilterAttributes = [
		'cn', 'commonname', 'uid', 'description',
		'sn', 'surname', 'gn', 'givenname', 'company', 'mail'
	];

	/**
	 * Constructor
	 *
	 * @param LAM\TYPES\ConfiguredType $type account type
	 */
	public function __construct(ConfiguredType $type) {
		$this->type = $type;
		$this->labels = [
			'nav' => _("Object count: %s"),
			'error_noneFound' => _("No objects found!"),
			'newEntry' => _("New object"),
			'deleteEntry' => _("Delete selected objects")];
		$this->configOptions = $this->listGetAllConfigOptions();
		$this->listReadOptionsFromCookie();
		$this->supportsPasswordQuickChange = $this->isSupportingPasswordQuickChange();
	}

	/**
	 * Reads the list options from the cookie value.
	 */
	private function listReadOptionsFromCookie(): void {
		if ((count($this->configOptions) > 0)
			&& isset($_COOKIE["ListOptions_" . $this->type->getId()])) {
			$cookieValue = $_COOKIE["ListOptions_" . $this->type->getId()];
			$valueParts = explode(";", $cookieValue);
			$values = [];
			for ($i = 0; $i < count($valueParts); $i++) {
				$key_value = explode('=', $valueParts[$i]);
				if (count($key_value) === 2) {
					$values[$key_value[0]] = $key_value[1];
				}
			}
			for ($i = 0; $i < count($this->configOptions); $i++) {
				if (isset($values[$this->configOptions[$i]->getID()])) {
					$this->configOptions[$i]->setValue($values[$this->configOptions[$i]->getID()]);
				}
			}
			// notify subclasses
			$this->listConfigurationChanged();
		}
	}

	/**
	 * Prints the HTML code to display the list view.
	 */
	public function showPage(): void {
		// do POST actions
		$postFragment = $this->listDoPost();
		// update filter
		$this->listBuildFilter();
		// get some parameters
		$this->listGetParams();
		// print HTML head
		$this->printHeader();
		// print messages when redirected from other pages
		$this->listPrintRedirectMessages();
		// refresh data if needed
		if ($this->refresh) {
			$this->listRefreshData();
		}
		// local filtering
		$this->applyLocalFilters();
		// sort rows by sort column
		if (!empty($this->entries)) {
			$this->listCreateSortMapping($this->entries);
		}
		// insert HTML fragment from listDoPost
		if ($postFragment !== null) {
			parseHtml('', $postFragment, [], true);
		}
		// config dialog
		$this->listPrintConfigurationPage();
		// show form
		echo "<form action=\"list.php?type=" . $this->type->getId() . "&amp;norefresh=true\" method=\"post\">\n";
		// draw account list if accounts were found
		if (!empty($this->entries)) {
			// buttons
			$this->listPrintButtons(false);
			// navigation bar
			$this->listDrawNavigationBar(count($this->entries));
			$this->printAccountTable($this->entries);
		}
		else {
			// buttons
			$this->listPrintButtons(true);
			// navigation bar
			$this->listDrawNavigationBar(count($this->entries));
			$accounts = [];
			$this->printAccountTable($accounts);
			echo "</table><br>\n";
		}
		$this->printFooter();
	}

	/**
	 * Builds the regular expressions from the filter values.
	 */
	protected function listBuildFilter(): void {
		if (isset($_GET['accountEditBack'])) {
			return;
		}
		$oldFilter = $this->filters;
		$this->serverSideFilterChanged = false;
		$this->filters = [];
		if (!isset($_POST['clear_filter'])) {
			// build filter array
			for ($i = 0; $i < count($this->attrArray); $i++) {
				$foundFilter = null;
				if (isset($_GET["filter" . strtolower($this->attrArray[$i])])) {
					$foundFilter = $_GET["filter" . strtolower($this->attrArray[$i])];
				}
				if (isset($_POST["filter" . strtolower($this->attrArray[$i])])) {
					$foundFilter = $_POST["filter" . strtolower($this->attrArray[$i])];
				}
				if (isset($foundFilter) && ($foundFilter != '')) {
					if (preg_match('/^[\\^]?([\p{L}\p{N} _\\*\\$\\.:@∞-])+[\\$]?$/iu', $foundFilter)) { // \p{L} matches any Unicode letter
						$this->filters[strtolower($this->attrArray[$i])] = $foundFilter;
					}
					else {
						StatusMessage('ERROR', _('Please enter a valid filter. Only letters, numbers and " _*$.@-" are allowed.'), htmlspecialchars($foundFilter));
					}
				}
			}
		}
		$filterAttrs = array_merge(array_keys($oldFilter), array_keys($this->filters));
		$filterAttrs = array_unique($filterAttrs);
		foreach ($filterAttrs as $attrName) {
			if (!$this->isAttributeFilteredByServer($attrName)) {
				continue;
			}
			if (!isset($oldFilter[$attrName]) || !isset($this->filters[$attrName]) || ($oldFilter[$attrName] != $this->filters[$attrName])) {
				$this->serverSideFilterChanged = true;
				break;
			}
		}
	}

	/**
	 * Determines the sort mapping and stores it in $this->sortMapping.
	 * The sort mapping is used to display the right rows when the account table is created.
	 *
	 * @param int[] $indexes the account list indexes
	 */
	protected function listCreateSortMapping(array $indexes): void {
		if (!is_string($this->sortColumn)) {
			return;
		}
		$toSort = [];
		if ($this->sortColumn !== 'dn') {
			foreach ($indexes as $index) {
				// sort by first attribute with name $sort
				$toSort[] = $this->ldapEntries[$index][$this->sortColumn][0] ?? '';
			}
		}
		else {
			foreach ($indexes as $index) {
				$toSort[] = $this->ldapEntries[$index][$this->sortColumn] ?? '';
			}
		}
		natcasesort($toSort);
		$sortResult = [];
		if ($this->sortDirection === 1) {
			foreach (array_keys($toSort) as $orig) {
				$sortResult[] = $orig;
			}
		}
		else {
			$counter = count($toSort);
			foreach (array_keys($toSort) as $orig) {
				$counter--;
				$sortResult[$counter] = $orig;
			}
		}
		$this->sortMapping = &$sortResult;
	}

	/**
	 * Draws a navigation bar to switch between pages
	 *
	 * @param int $count number of account entries
	 */
	protected function listDrawNavigationBar($count): void {
		$filter = $this->getFilterAsTextForURL();
		$row = new htmlResponsiveRow();
		$row->setCSSClasses(['maxrow']);
		$countLabel = new htmlOutputText(sprintf($this->labels['nav'], $count));
		$row->add($countLabel, 12, 6, 6);
		$navGroup = new htmlGroup();
		if ($count > $this->maxPageEntries) {
			if ($this->page !== 1) {
				$linkHref = "list.php?type=" . $this->type->getId() . "&norefresh=true&page=1" .
					"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter;
				$link = new htmlLink(null, $linkHref, '../../graphics/go-first.svg');
				$link->setTitle(_('Jump to first page'));
				$link->setCSSClasses(['icon']);
				$navGroup->addElement($link);
			}
			if ($this->page > 11) {
				$linkHref = "list.php?type=" . $this->type->getId() . "&norefresh=true&page=" . ($this->page - 10) .
					"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter;
				$link = new htmlLink(null, $linkHref, '../../graphics/go-previous.svg');
				$link->setTitle(_('Jump 10 pages backward'));
				$link->setCSSClasses(['icon']);
				$navGroup->addElement($link);
			}
			$pageCount = (int) ceil($count / $this->maxPageEntries);
			for ($i = $this->page - 6; $i < ($this->page + 5); $i++) {
				if ($i >= $pageCount) {
					break;
				}
                elseif ($i < 0) {
					continue;
				}
				if ($i === $this->page - 1) {
					$url = "list.php?type=" . $this->type->getId() . "&norefresh=true" .
						"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter;
					$navInput = new htmlInputField('listNavPage', (string) ($i + 1));
					$navInput->setMinimumAndMaximumNumber(1, $pageCount);
					$navInput->setCSSClasses(['listPageInput']);
					$navInput->setOnKeyPress('listPageNumberKeyPress(\'' . $url . '\', event);');
					$navInput->setAccessibilityLabel(_('Page'));
					$navGroup->addElement($navInput);
				}
				else {
					$linkHref = "list.php?type=" . $this->type->getId() . "&norefresh=true&page=" . ($i + 1) .
						"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter;
					$link = new htmlLink((string) ($i + 1), $linkHref);
					$navGroup->addElement($link);
				}
			}
			if ($this->page < ($pageCount - 10)) {
				$linkHref = "list.php?type=" . $this->type->getId() . "&norefresh=true&page=" . ($this->page + 10) .
					"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter;
				$link = new htmlLink(null, $linkHref, '../../graphics/go-next.svg');
				$link->setTitle(_('Jump 10 pages forward'));
				$link->setCSSClasses(['icon']);
				$navGroup->addElement($link);
			}
			if ($this->page < $pageCount) {
				$linkHref = "list.php?type=" . $this->type->getId() . "&norefresh=true&page=" . $pageCount .
					"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter;
				$link = new htmlLink(null, $linkHref, '../../graphics/go-last.svg');
				$link->setTitle(_('Jump to last page'));
				$link->setCSSClasses(['icon']);
				$navGroup->addElement($link);
			}
		}
		$row->add($navGroup, 12, 6, 6, 'responsiveLabel');
		parseHtml(null, $row, [], false);
	}

	/**
	 * Returns the filter as text to be used as URL parameter.
	 *
	 * @return string filter text
	 */
	protected function getFilterAsTextForURL(): string {
		$text = '';
		foreach ($this->filters as $attr => $filter) {
			$text .= "&filter" . strtolower($attr) . '=' . $filter;
		}
		return $text;
	}

	/**
	 * Prints the entry list
	 *
	 * @param int[] $indexes entry indexes
	 */
	private function printAccountTable($indexes): void {
		$titles = $this->descArray;
		array_unshift($titles, _('Actions'));
		$data = [];
		$data[] = $this->getSortingElements();
		$data[] = $this->getFilterElements();
		$onClickEvents = [];
		$onDoubleClickEvents = [];
		$this->addDataElements($data, $indexes, $onClickEvents, $onDoubleClickEvents);

		$table = new htmlResponsiveTable($titles, $data);
		$table->setCSSClasses(['accountlist']);
		$table->setOnClickEvents($onClickEvents);
		$table->setOnDoubleClickEvents($onDoubleClickEvents);

		parseHtml(null, $table, [], false);
	}

	/**
	 * Returns the elements to show in sorting row.
	 *
	 * @return htmlElement[] elements
	 */
	private function getSortingElements() {
		$filter = $this->getFilterAsTextForURL();
		$sortElements = [new htmlSpan(new htmlOutputText(_('Sort sequence')), ['nowrap'])];
		foreach ($this->attrArray as $attributeName) {
			$link = "list.php?type=" . $this->type->getId() . "&" .
				"sort=" . strtolower($attributeName) . $filter . "&norefresh=y";
			$buttons = new htmlGroup();
			$down = new htmlLink(null, $link . '&sortdirection=1', '../../graphics/pan-down.svg');
			if (strtolower($attributeName) == $this->sortColumn) {
				if ($this->sortDirection < 0) {
					$down->setCSSClasses(['icon noMarginSides']);
					$down->setTitle(_('Sort ascending'));
					$buttons->addElement($down);
					$up = new htmlLink(null, $link . '&sortdirection=-1', '../../graphics/pan-up.svg');
					$up->setCSSClasses(['icon icon-active noMarginSides']);
				}
				else {
					$down->setCSSClasses(['icon icon-active noMarginSides']);
					$down->setTitle(_('Sort ascending'));
					$buttons->addElement($down);
					$up = new htmlLink(null, $link . '&sortdirection=-1', '../../graphics/pan-up.svg');
					$up->setCSSClasses(['icon noMarginSides']);
				}
			}
			else {
				$down->setCSSClasses(['icon noMarginSides']);
				$down->setTitle(_('Sort ascending'));
				$buttons->addElement($down);
				$up = new htmlLink(null, $link . '&sortdirection=-1', '../../graphics/pan-up.svg');
				$up->setCSSClasses(['icon noMarginSides']);
			}
			$up->setTitle(_('Sort descending'));
			$buttons->addElement($up);
			$sortElements[] = $buttons;
		}
		return $sortElements;
	}

	/**
	 * Returns the elements to show in filter row.
	 *
	 * @return htmlElement[] elements
	 */
	private function getFilterElements() {
		$actionElement = new htmlGroup();
		$selectAll = new htmlInputCheckbox('tableSelectAll', false);
		$selectAll->setCSSClasses(['align-middle']);
		$selectAll->setOnClick('list_switchAccountSelection();');
		$selectAll->setTitle(_('Select all'));
		$actionElement->addElement($selectAll);
		$actionElement->addElement(new htmlSpacer('1rem', null));
		$actionElement->addElement(new htmlOutputText(_('Filter')));
		$filterButton = new htmlButton('apply_filter', 'filter.svg', true);
		$filterButton->setTitle(_("Here you can input simple filter expressions (e.g. 'value' or 'v*'). The filter is case-insensitive."));
		$actionElement->addElement($filterButton);
		if (count($this->filters) > 0) {
			$clearFilterButton = new htmlButton('clear_filter', 'del.svg', true);
			$clearFilterButton->setTitle(_('Clear filter'));
			$actionElement->addElement($clearFilterButton);
		}

		$filterElements = [new htmlDiv(null, $actionElement, ['lam-listtools'])];
		$clearFilter = isset($_POST['clear_filter']);
		foreach ($this->attrArray as $attributeName) {
			$attributeName = strtolower($attributeName);
			if ($this->canBeFiltered($attributeName)) {
				$filterElements[] = $this->getFilterArea($attributeName, $clearFilter);
			}
			else {
				$filterElements[] = new htmlOutputText('');
			}
		}
		return $filterElements;
	}

	/**
	 * Prints the content of a single attribute filter area.
	 *
	 * @param string $attrName attribute name
	 * @param bool $clearFilter true if filter value should be cleared
	 * @return htmlElement element to show
	 */
	protected function getFilterArea(string $attrName, bool $clearFilter): htmlElement {
		if ($attrName === self::ATTR_ACCOUNT_STATUS) {
			return $this->getAccountStatusFilterArea($clearFilter);
		}
		$value = "";
		if (!$clearFilter && isset($this->filters[$attrName])) {
			$value = $this->filters[$attrName];
		}
		$filterInput = new htmlInputField('filter' . $attrName, $value, null);
		$filterInput->setOnKeyPress("SubmitForm('apply_filter', event);");
		$filterInput->setFieldSize(null);
		$filterInput->setTitle(_('Filter'));
		return $filterInput;
	}

	/**
	 * Returns the filter for account status.
	 *
	 * @param bool $clearFilter filter should be cleared
	 */
	protected function getAccountStatusFilterArea(bool $clearFilter): htmlElement {
		$value = "-";
		if (!$clearFilter && isset($this->filters[self::ATTR_ACCOUNT_STATUS])) {
			$value = $this->filters[self::ATTR_ACCOUNT_STATUS];
		}
		$filterOptions = [
			'' => '',
			_('Unlocked') => self::FILTER_UNLOCKED,
			_('Partially locked') => self::FILTER_SEMILOCKED,
			_('Locked') => self::FILTER_LOCKED,
			_('Expired') => self::FILTER_EXPIRED,
		];
		$filterInput = new htmlSelect('filter' . strtolower(self::ATTR_ACCOUNT_STATUS), $filterOptions, [$value]);
		$filterInput->setCSSClasses([$this->type->getScope() . '-bright']);
		$filterInput->setHasDescriptiveElements(true);
		$filterInput->setOnchangeEvent('document.getElementsByName(\'apply_filter\')[0].click();');
		$filterInput->setAccessibilityLabel(_('Filter'));
		return $filterInput;
	}

	/**
	 * Adds the LDAP data elements to the given array.
	 *
	 * @param mixed[][] $data data for responsible table
	 * @param int[] $entryIndexes entry indexes
	 * @param array<int, string> $onClickEvents row number => code
	 * @param array<int, string> $onDoubleClickEvents row number => code
	 */
	private function addDataElements(&$data, $entryIndexes, &$onClickEvents, &$onDoubleClickEvents): void {
		// calculate which rows to show
		$table_begin = ($this->page - 1) * $this->maxPageEntries;
		$table_end = ($this->page * $this->maxPageEntries) > count($entryIndexes) ? count($entryIndexes) : $this->page * $this->maxPageEntries;
		// get sort mapping
		if (empty($this->sortMapping)) {
			$this->sortMapping = [];
            foreach ($entryIndexes as $entryIndex) {
				$this->sortMapping[$entryIndex] = $entryIndex;
			}
		}
		// get custom render functions
		$renderFunctions = [];
		$modules = $this->type->getModules();
		foreach ($modules as $module) {
			$moduleObj = moduleCache::getModule($module, $this->type->getScope());
			foreach ($this->attrArray as $attributeName) {
				$attributeName = strtolower($attributeName);
				$renderFunction = $moduleObj->getListRenderFunction($attributeName, $this->type);
				if ($renderFunction !== null) {
					$renderFunctions[$attributeName] = $renderFunction;
				}
			}
		}
		// print account list
		for ($i = $table_begin; $i < $table_end; $i++) {
			$row = [];
			$index = $this->sortMapping[$i];
			$rowID = base64_encode($this->ldapEntries[$entryIndexes[$index]]['dn']);
			$actionElement = new htmlGroup();
			$checkbox = new htmlInputCheckbox($rowID, false);
			$checkbox->setOnClick("list_click('" . $rowID . "');");
			$checkbox->setCSSClasses(['accountBoxUnchecked align-middle']);
			$checkbox->setTitle(_('Select'));
			$actionElement->addElement($checkbox);
			$actionElement->addElement(new htmlSpacer('0.5rem', null));
			$rowNumber = $i - $table_begin + 2;
			$onClickEvents[$rowNumber] = "list_click('" . $rowID . "');";
			$onDoubleClickEvents[$rowNumber] = "top.location.href='../account/edit.php?type=" . $this->type->getId() . "&amp;DN=" . rawurlencode($this->ldapEntries[$entryIndexes[$index]]['dn']) . "';";
			$this->addToolLinks($this->ldapEntries[$entryIndexes[$index]], $rowID, $actionElement);
			$row[] = new htmlDiv(null, $actionElement, ['lam-listtools']);
			foreach ($this->attrArray as $attributeName) {
				$attributeName = strtolower($attributeName);
				if (!empty($renderFunctions[$attributeName])) {
					$row[] = $renderFunctions[$attributeName]($this->ldapEntries[$entryIndexes[$index]], $attributeName);
				}
				else {
					$row[] = $this->getTableCellContent($this->ldapEntries[$entryIndexes[$index]], $attributeName);
				}
			}
			$data[] = $row;
		}
	}

	/**
	 * Adds the tool image links (e.g. edit and delete) for each account.
	 *
	 * @param array<string, string[]|string> $account LDAP attributes
	 * @param string $id account ID
	 * @param htmlGroup $element location where to add tools
	 */
	private function addToolLinks($account, $id, $element): void {
		// edit link
		$editLink = new htmlLink('', "../account/edit.php?type=" . $this->type->getId() . "&DN='" . rawurlencode($account['dn']) . "'", '../../graphics/edit.svg');
		$editLink->setTitle(_("Edit"));
		$editLink->setCSSClasses(['lam-margin-smaller', 'icon']);
		$element->addElement($editLink);
		// delete link
		if (checkIfWriteAccessIsAllowed($this->type->getId()) && checkIfDeleteEntriesIsAllowed($this->type->getId())) {
			$deleteLink = new htmlLink('', "deletelink.php?type=" . $this->type->getId() . "&DN='" . rawurlencode($account['dn']) . "'", '../../graphics/delete.svg');
			$deleteLink->setTitle(_("Delete"));
			$deleteLink->setCSSClasses(['lam-margin-smaller', 'icon']);
			$element->addElement($deleteLink);
		}
		// copy link
		if (checkIfWriteAccessIsAllowed($this->type->getId()) && checkIfNewEntriesAreAllowed($this->type->getId())) {
			$copyLink = new htmlLink('', "../account/edit.php?type=" . $this->type->getId() . "&copyDn='" . rawurlencode($account['dn']) . "'", '../../graphics/copy.svg');
			$copyLink->setTitle(_("Copy"));
			$copyLink->setCSSClasses(['lam-margin-smaller', 'icon']);
			$element->addElement($copyLink);
		}
		// PDF button
		$pdfStructurePersistenceManager = new PdfStructurePersistenceManager();
		$pdfStructures = $pdfStructurePersistenceManager->getPDFStructures($_SESSION['config']->getName(), $this->type->getId());
		if (!empty($pdfStructures)) {
			$pdfButton = new htmlButton("createPDF_" . $id, 'pdf.svg', true);
			$pdfButton->setTitle(_('Create PDF file'));
			$pdfButton->setCSSClasses(['lam-margin-smaller']);
			$element->addElement($pdfButton);
		}
		// password quick change
		if (isLAMProVersion() && $this->supportsPasswordQuickChange && checkIfPasswordChangeIsAllowed()) {
			$pwdChangeButton = new htmlLink('', "changePassword.php?type=" . $this->type->getId() . "&DN=" . rawurlencode($account['dn']), '../../graphics/key.svg');
			$pwdChangeButton->setTitle(_('Change password'));
			$pwdChangeButton->setCSSClasses(['lam-margin-smaller', 'icon']);
			$element->addElement($pwdChangeButton);
		}
		// additional tools
		$tools = $this->getAdditionalTools();
		for ($i = 0; $i < count($tools); $i++) {
			$toolLink = new htmlLink('', $tools[$i]->getLinkTarget() . "?type=" . $this->type->getId() . "&DN='" . rawurlencode($account['dn']) . "'", '../../graphics/' . $tools[$i]->getImage());
			$toolLink->setTitle($tools[$i]->getName());
			$toolLink->setCSSClasses(['lam-margin-smaller', 'icon']);
			$element->addElement($toolLink);
		}
	}

	/**
	 * Returns if this account supports the password quick change page.
	 *
	 * @return bool quick change supported
	 */
	private function isSupportingPasswordQuickChange(): bool {
		$modules = $this->type->getModules();
		foreach ($modules as $module) {
			if (!in_array(passwordService::class, class_implements($module))) {
				continue;
			}
			$moduleObj = new $module($this->type->getScope());
			if (($moduleObj instanceof passwordService) && $moduleObj->supportsPasswordQuickChangePage()) {
				return true;
			}
		}
		return false;
	}

	/**
	 * Returns if this account supports the account status column.
	 *
	 * @return bool quick change supported
	 */
	private function isSupportingAccountStatus(): bool {
		$modules = $this->type->getModules();
		foreach ($modules as $module) {
			if (!in_array('AccountStatusProvider', class_implements($module))) {
				continue;
			}
			return true;
		}
		return false;
	}

	/**
	 * Returns if the given attribute can be filtered.
	 * If filtering is not possible then no filter box will be displayed.
	 * By default all attributes can be filtered.
	 *
	 * @param String $attr attribute name
	 * @return boolean filtering possible
	 */
	protected function canBeFiltered($attr) {
		return true;
	}

	/**
	 * Returns the content of a cell in the account list for a given LDAP entry and attribute.
	 *
	 * @param array<string, string[]|string> $entry LDAP attributes
	 * @param string $attribute attribute name
	 * @return htmlElement|null content
	 */
	protected function getTableCellContent(&$entry, &$attribute): ?htmlElement {
		// account status
		if ($attribute === self::ATTR_ACCOUNT_STATUS) {
			return $this->getAccountStatus($entry);
		}
		if (($attribute === 'dn') && is_string($entry[$attribute])) {
			return new htmlOutputText(getAbstractDN($entry[$attribute]));
		}
		// print all attribute entries separated by "; "
		if (isset($entry[$attribute]) && count($entry[$attribute]) > 0) {
            // sort array
            natcasesort($entry[$attribute]);
            return new htmlOutputText(implode("; ", $entry[$attribute]));
		}
		return null;
	}

	/**
	 * Manages all POST actions (e.g. button pressed) for the account lists.
	 *
	 * @return htmlElement|null HTML fragment to insert into beginning of account list
	 */
	protected function listDoPost(): htmlElement|null {
		if (!empty($_POST)) {
			validateSecurityToken();
		}
		// check if button was pressed and if we have to add/delete an account or call file upload
		if (isset($_POST['new']) || isset($_POST['del']) || isset($_POST['fileUpload'])) {
			if (!checkIfWriteAccessIsAllowed($this->type->getId())) {
				die();
			}
			// add new account
			if (isset($_POST['new']) && checkIfNewEntriesAreAllowed($this->type->getId())) {
				metaRefresh("../account/edit.php?type=" . $this->type->getId() . "&suffix=" . $this->suffix);
				exit;
			}
			// delete account(s)
            if (isset($_POST['del']) && checkIfDeleteEntriesIsAllowed($this->type->getId())) {
				// search for checkboxes
				$accounts = array_keys($_POST, "on");
				// build DN list
				$_SESSION['delete_dn'] = [];
				for ($i = 0; $i < count($accounts); $i++) {
					if ($accounts[$i] == 'tableSelectAll') {
						continue;
					}
					$_SESSION['delete_dn'][] = base64_decode($accounts[$i]);
				}
				if ($accounts !== []) {
					metaRefresh("../delete.php?type=" . $this->type->getId());
					exit;
				}
			}
			// file upload
            elseif (isset($_POST['fileUpload']) && checkIfNewEntriesAreAllowed($this->type->getId())) {
				metaRefresh("../upload/masscreate.php?type=" . $this->type->getId());
				exit;
			}
		}
		// PDF button
		foreach (array_keys($_POST) as $key) {
			if (strpos($key, 'createPDF_') > -1) {
				$parts = explode("_", $key);
				if (count($parts) === 2) {
					$this->showPDFPage($parts[1]);
					exit;
				}
			}
		}
		// PDF creation Ok
		if (isset($_POST['createPDFok'])) {
			try {
				$pdfStruct = (string) $_POST['pdf_structure'];
				$pdfStructurePersistenceManager = new PdfStructurePersistenceManager();
				$pdfStructures = $pdfStructurePersistenceManager->getPDFStructures($_SESSION['config']->getName(), $this->type->getId());
				if (!in_array($pdfStruct, $pdfStructures)) {
					logNewMessage(LOG_ERR, 'Invalid PDF structure: ' . $pdfStruct);
					die();
				}
				$pdfFont = (string) $_POST['pdf_font'];
				$fonts = getPdfFonts();
				if (!in_array($pdfFont, $fonts)) {
					logNewMessage(LOG_ERR, 'Invalid font name: ' . $pdfFont);
					die();
				}
				$option = $_POST['createFor'];
				$fileName = '';
				// create for clicked account
				if ($option == 'DN') {
					$_SESSION["accountPDF"] = new accountContainer($this->type, "accountPDF");
					$_SESSION["accountPDF"]->load_account(base64_decode($_POST['clickedAccount']));
					$fileName = createModulePDF([$_SESSION["accountPDF"]], $pdfStruct, $pdfFont);
					unset($_SESSION["accountPDF"]);
				} // create for all selected accounts
                elseif ($option == 'SELECTED') {
					// search for checkboxes
					$accounts = array_keys($_POST, "on");
					$list = [];
					// load accounts from LDAP
					for ($i = 0; $i < count($accounts); $i++) {
						$_SESSION["accountPDF-$i"] = new accountContainer($this->type, "accountPDF-$i");
						$_SESSION["accountPDF-$i"]->load_account(base64_decode($accounts[$i]));
						$list[$i] = $_SESSION["accountPDF-$i"];
					}
					if ($list !== []) {
						$fileName = createModulePDF($list, $pdfStruct, $pdfFont);
						for ($i = 0; $i < count($accounts); $i++) {
							unset($_SESSION["accountPDF-$i"]);
						}
					}
				} // create for all accounts
                elseif ($option == 'ALL') {
					$list = [];
					foreach ($this->entries as $entryPos) {
						$_SESSION["accountPDF-$entryPos"] = new accountContainer($this->type, "accountPDF-$entryPos");
						$_SESSION["accountPDF-$entryPos"]->load_account($this->ldapEntries[$entryPos]['dn']);
						$list[$entryPos] = $_SESSION["accountPDF-$entryPos"];
					}
					if ($list !== []) {
						$fileName = createModulePDF($list, $pdfStruct, $pdfFont);
						foreach ($this->entries as $entryPos) {
							// clean session
							unset($_SESSION["accountPDF-$entryPos"]);
						}
					}
				}
                elseif ($option == 'SESSION') {
					$fileName = createModulePDF([$_SESSION[$_POST['PDFSessionID']]], $pdfStruct, $pdfFont);
					unset($_SESSION[$_POST['PDFSessionID']]);
				}
				if (!empty($fileName)) {
					$tempFilesManager = new LamTemporaryFilesManager();
					return new htmlJavaScript("window.open('" . $tempFilesManager->getDownloadLink($fileName) . "', '_blank');");
				}
			}
			catch (LAMException $e) {
				return new htmlStatusMessage('ERROR', $e->getTitle(), $e->getMessage());
			}
		}
		// check if back from configuration page
		if ((count($this->configOptions) > 0) && isset($_POST['saveConfigOptions'])) {
			$cookieValue = '';
			for ($i = 0; $i < count($this->configOptions); $i++) {
				$this->configOptions[$i]->fillFromPostData();
				$cookieValue .= $this->configOptions[$i]->getID() . "=" . $this->configOptions[$i]->getValue() . ';';
			}
			// save options as cookie for one year
			$cookieOptions = lamDefaultCookieOptions();
			$cookieOptions['expires'] = time() + (60 * 60 * 24 * 365);
			setcookie("ListOptions_" . $this->type->getId(), $cookieValue, $cookieOptions);
			// notify subclasses
			$this->listConfigurationChanged();
		}
		return null;
	}

	/**
	 * Shows the page where the user may select the PDF options.
	 *
	 * @param string|null $id account ID
	 */
	private function showPDFPage($id): void {
		$sessionObject = null;
		$PDFSessionID = null;
		if (($id == null) && isset($_GET['PDFSessionID'])) {
			$PDFSessionID = $_GET['PDFSessionID'];
			$sessionObject = $_SESSION[$PDFSessionID];
		}
		// search for checkboxes
		$selAccounts = array_keys($_POST, "on");
		if (!in_array($id, $selAccounts) && ($id !== null)) {
			$selAccounts[] = $id;
		}
        if (in_array('tableSelectAll', $selAccounts)) {
            $selAccounts = array_delete(['tableSelectAll'], $selAccounts);
        }
		// get possible PDF structures
		$pdfStructurePersistenceManager = new PdfStructurePersistenceManager();
		$pdf_structures = $pdfStructurePersistenceManager->getPDFStructures($_SESSION['config']->getName(), $this->type->getId());

		$this->printHeader();

		echo "<div class=\"smallPaddingContent\">\n";
		$refreshParam = '&amp;norefresh=true';
		if (isset($_GET['refresh']) && ($_GET['refresh'] == 'true')) {
			$refreshParam = '&amp;refresh=true';
		}
		echo "<form action=\"list.php?type=" . $this->type->getId() . $refreshParam . "\" method=\"post\">\n";

		$container = new htmlResponsiveRow();
		$container->add(new htmlSubTitle(_('Create PDF file')));

		$container->add(new htmlResponsiveSelect('pdf_structure', $pdf_structures, ['default'], _('PDF structure'), '405'));
		$fonts = getPdfFonts();
		$fontSelection = new htmlResponsiveSelect('pdf_font', $fonts, [], _('Font'), '411');
		$fontSelection->setCSSClasses(['lam-save-selection']);
		$fontSelection->setHasDescriptiveElements(true);
		$fontSelection->setSortElements(false);
		$container->add($fontSelection);

		$container->addVerticalSpacer('1rem');
		$container->addLabel(new htmlOutputText(_('Create for')));
		// check if account object is already in session
		if ($sessionObject != null) {
			$container->addField(new htmlOutputText(getAbstractDN($sessionObject->finalDN)));
			$container->add(new htmlHiddenInput('createFor', 'SESSION'), 0);
			$container->add(new htmlHiddenInput('PDFSessionID', $PDFSessionID), 0);
		}
		else {
			$radioOptions = [
				getAbstractDN(base64_decode($id)) => 'DN',
				sprintf(_('All selected accounts (%s)'), count($selAccounts)) => 'SELECTED',
				sprintf(_('All accounts (%s)'), count($this->entries)) => 'ALL'
			];
			$container->addField(new htmlRadio('createFor', $radioOptions, 'DN'));
		}

		$container->addVerticalSpacer('2rem');
		$container->addLabel(new htmlOutputText('&nbsp;', false));
		$buttonContainer = new htmlGroup();
        $okButton = new htmlButton('createPDFok', _('Ok'));
        $okButton->setCSSClasses(['lam-primary']);
		$buttonContainer->addElement($okButton);
		$buttonContainer->addElement(new htmlSpacer('0.5rem', null));
		$buttonContainer->addElement(new htmlButton('createPDFCancel', _('Cancel')));
		$container->addField($buttonContainer);
		// hidden inputs for selected accounts
		for ($i = 0; $i < count($selAccounts); $i++) {
			$container->add(new htmlHiddenInput($selAccounts[$i], 'on'), 0);
		}
		$container->add(new htmlHiddenInput('clickedAccount', $id), 0);
		addSecurityTokenToMetaHTML($container);

		parseHtml(null, $container, [], false);

		$this->printFooter();
	}

	/**
	 * Prints a combobox with possible sub-DNs.
	 *
	 * @return htmlGroup OU selection (may be empty)
	 */
	protected function listShowOUSelection() {
		$group = new htmlGroup();
		if (count($this->possibleSuffixes) > 1) {
			$suffixList = [];
			for ($i = 0; $i < count($this->possibleSuffixes); $i++) {
				$suffixList[getAbstractDN($this->possibleSuffixes[$i])] = $this->possibleSuffixes[$i];
			}
			$suffixSelect = new htmlSelect('suffix', $suffixList, [$this->suffix]);
			$suffixSelect->setOnchangeEvent("listOUchanged('" . $this->type->getId() . "', this)");
			$suffixSelect->setRightToLeftTextDirection(true);
			$suffixSelect->setSortElements(false);
			$suffixSelect->setHasDescriptiveElements(true);
			$suffixSelect->setAccessibilityLabel(_('Suffix'));
			$group->addElement($suffixSelect);
		}
		return $group;
	}

	/**
	 * Prints the create and delete buttons.
	 *
	 * @param boolean $createOnly true if only the create button should be displayed
	 */
	protected function listPrintButtons($createOnly): void {
		$row = new htmlResponsiveRow();
		$row->setCSSClasses(['maxrow lam-list-buttons']);
		$left = new htmlGroup();
		// button part
		if (checkIfWriteAccessIsAllowed($this->type->getId())) {
			// add button
			if (checkIfNewEntriesAreAllowed($this->type->getId())) {
				$newButton = new htmlButton('new', $this->labels['newEntry']);
				$newButton->setCSSClasses(['lam-primary fullwidth-mobile-only']);
				$left->addElement($newButton);
			}
			if ($this->type->getBaseType()->supportsFileUpload() && checkIfNewEntriesAreAllowed($this->type->getId())
				&& $_SESSION['config']->isToolActive('toolFileUpload')) {
				$uploadButton = new htmlButton('fileUpload', _('File upload'));
				$uploadButton->setCSSClasses(['fullwidth-mobile-only lam-secondary']);
				$left->addElement($uploadButton);
			}
			// delete button
			if (!$createOnly && checkIfDeleteEntriesIsAllowed($this->type->getId())) {
				$delButton = new htmlButton('del', $this->labels['deleteEntry']);
				$delButton->setCSSClasses(['lam-danger fullwidth-mobile-only']);
				$left->addElement($delButton);
			}
		}

		// OU selection and settings
		$right = new htmlResponsiveRow();
		$right->add($this->listShowOUSelection(), 12, 12, 10);
		$rightButtonGroup = new htmlGroup();
		$refreshButton = new htmlButton('refresh', 'refresh.svg', true);
		$refreshButton->setTitle(_("Refresh"));
		$rightButtonGroup->addElement($refreshButton);
		$settingsLink = new htmlLink('', '#', '../../graphics/configure.svg');
		$settingsLink->setOnClick('window.lam.accountLists.listShowSettingsDialog(\'' . _('Change list settings') . '\', \'' . _('Ok') . '\', \'' . _('Cancel') . '\');');
		$settingsLink->setTitle(_('Change settings'));
		$settingsLink->setCSSClasses(['icon']);
		$rightButtonGroup->addElement($settingsLink);
		$right->add($rightButtonGroup, 12, 12, 2);

		$this->addExtraInputElementsToTopArea($left, $right);
		$row->add($left, 12, 6, 6, 'text-left');
		$row->add($right, 12, 6, 6, 'text-right');
		parseHtml(null, $row, [], false);
	}

	/**
	 * Can be used by subclasses to add e.g. additional buttons to the top area.
	 *
	 * @param htmlGroup $left left part
	 * @param htmlResponsiveRow $right right part
	 */
	protected function addExtraInputElementsToTopArea(&$left, &$right): void {
		// only used by subclasses
	}

	/**
	 * Prints the header part of the page.
	 */
	private function printHeader(): void {
		include_once __DIR__ . '/adminHeader.inc';
		$row = new htmlResponsiveRow();
		$row->setCSSClasses(['maxrow']);
		$row->add(new htmlTitle($this->type->getAlias()));
		parseHtml(null, $row, [], true);
		$this->printHeaderContent();
	}

	/**
	 * Prints any extra HTML for the header part.
	 */
	protected function printHeaderContent(): void {
		// implemented by child classes if needed
	}

	/**
	 * Prints the footer area of the page.
	 */
	private function printFooter(): void {
		$this->printFooterContent();
		include_once __DIR__ . '/adminFooter.inc';
	}

	/**
	 * Prints any extra HTML for the footer part.
	 */
	protected function printFooterContent(): void {
		?>
        <input type="hidden" name="<?php echo getSecurityTokenName(); ?>"
               value="<?php echo getSecurityTokenValue(); ?>">
        </form>
		<?php
	}

	/**
	 * Returns an hash array containing with all attributes to be shown and their descriptions.
	 * Format: array(attribute => description)
	 *
	 * @return array<string, string> attribute list
	 */
	protected function listGetAttributeDescriptionList(): array {
		$attrs = $this->type->getAttributes();
		$ret = [];
		$predefinedDescriptions = $this->type->getBaseType()->getListAttributeDescriptions();
		$predefinedDescriptions = array_change_key_case($predefinedDescriptions);
		foreach ($attrs as $attr) {
			$ret[$attr->getAttributeName()] = $attr->getAlias($predefinedDescriptions);
		}
		if ($this->showAccountStatus) {
			$ret[self::ATTR_ACCOUNT_STATUS] = _('Account status');
		}
		return $ret;
	}

	/**
	 * Sets some internal parameters.
	 */
	protected function listGetParams(): void {
		if (isset($_GET['accountEditBack'])) {
			$this->refresh = true;
			return;
		}
		// check if only PDF should be shown
		if (isset($_GET['printPDF'])) {
			$this->showPDFPage(null);
			exit();
		}
		// get current page
		$this->page = empty($_GET["page"]) ? 1 : $_GET["page"];
		// generate attribute-description table
		$temp_array = $this->listGetAttributeDescriptionList();
		$this->attrArray = array_keys($temp_array);    // list of LDAP attributes to show
		$this->descArray = array_values($temp_array);    // list of descriptions for the attributes
		// get sorting column
		if (isset($_GET["sort"]) && in_array_ignore_case($_GET["sort"], $this->attrArray)) {
			if ($_GET["sort"] == $this->sortColumn) {
				$this->sortDirection = -$this->sortDirection;
			}
			else {
				$this->sortColumn = $_GET["sort"];
				$this->sortDirection = 1;
			}
		}
		else {
			$this->sortColumn = strtolower($this->attrArray[0]);
			$this->sortDirection = 1;
		}
		// get sort order
		if (isset($_GET['sortdirection'])) {
			$this->sortDirection = ($_GET['sortdirection'] === '1') ? 1 : -1;
		}
		// check search suffix
		if (isset($_POST['suffix'])) {
			// new suffix selected via combobox
			$this->suffix = $_POST['suffix'];
		}
        elseif (isset($_GET['suffix'])) {
			// new suffix selected via combobox
			$this->suffix = $_GET['suffix'];
		}
        elseif (empty($this->suffix)) {
			// default suffix
			$this->suffix = $this->type->getSuffix();
		}
		// check if LDAP data should be refreshed
		$this->refresh = true;
		if (isset($_GET['norefresh'])) {
			$this->refresh = false;
		}
		if (isset($_POST['refresh'])) {
			$this->refresh = true;
		}
		if (isset($_POST['apply_filter']) || isset($_POST['clear_filter'])) {
			$noRefresh = '&norefresh=true';
			if ($this->serverSideFilterChanged) {
				$this->refresh = true;
				$noRefresh = '';
			}
			$filter = $this->getFilterAsTextForURL();
			metaRefresh("list.php?type=" . $this->type->getId() . "&page=1" .
				"&sort=" . $this->sortColumn . "&sortdirection=" . $this->sortDirection . $filter . $noRefresh);
			exit();
		}
	}

	/**
	 * Rereads the entries from LDAP.
	 */
	protected function listRefreshData(): void {
		// check suffix
		if (empty($this->suffix)) {
			$this->suffix = $this->type->getSuffix();  // default suffix
		}
		// configure search filter
		$module_filter = get_ldap_filter($this->type->getId());  // basic filter is provided by modules
		$filter = "(&" . $module_filter . $this->buildLDAPAttributeFilter() . ")";
		$attrs = $this->attrArray;
		// remove virtual attributes from list
		for ($i = 0; $i < count($attrs); $i++) {
			if (str_starts_with($attrs[$i], self::VIRTUAL_ATTRIBUTE_PREFIX)) {
				unset($attrs[$i]);
			}
		}
		$attrs = array_values($attrs);
		// include additional attributes
		$additionalAttrs = $this->getAdditionalLDAPAttributesToRead();
		for ($i = 0; $i < count($additionalAttrs); $i++) {
			if (!in_array_ignore_case($additionalAttrs[$i], $attrs)) {
				$attrs[] = $additionalAttrs[$i];
			}
		}
		$this->ldapEntries = searchLDAP($this->suffix, $filter, $attrs);
		$this->entries = [];
		foreach ($this->ldapEntries as $index) {
			$this->entries[] = $index;
		}
		$lastError = getLastLDAPError();
		if ($lastError != null) {
			call_user_func_array(StatusMessage(...), $lastError);
		}
		// generate list of possible suffixes
		$this->possibleSuffixes = $this->type->getSuffixList();
		// show account status
		if ($this->showAccountStatus) {
			$this->injectAccountStatusAttribute();
		}
	}

	/**
	 * Builds the LDAP filter based on the filter entries in the GUI.
	 *
	 * @return String LDAP filter
	 */
	protected function buildLDAPAttributeFilter() {
		$text = '';
		foreach ($this->filters as $attr => $filter) {
			if (!$this->isAttributeFilteredByServer($attr)) {
				continue;
			}
			$filterExpression = $filter;
			if (str_starts_with($filter, '^')) {
				$filterExpression = substr($filterExpression, 1);
			}
            elseif (!str_starts_with($filter, '*')) {
				$filterExpression = '*' . $filterExpression;
			}
			if (strrpos($filter, '$') === (strlen($filter) - 1)) {
				$filterExpression = substr($filterExpression, 0, -1);
			}
            elseif (strrpos($filter, '*') !== (strlen($filter) - 1)) {
				$filterExpression .= '*';
			}
			$text .= '(' . $attr . '=' . $filterExpression . ')';
		}
		return $text;
	}

	/**
	 * Specifies if the given attribute name is used for server side filtering (LDAP filter string).
	 *
	 * @param string $attrName attribute name
	 * @return bool filter server side
	 */
	protected function isAttributeFilteredByServer($attrName) {
		// do not filter status server side
		if ($attrName === self::ATTR_ACCOUNT_STATUS) {
			return false;
		}
		return in_array(strtolower($attrName), $this->serverSideFilterAttributes);
	}

	/**
	 * Applies any local filters for attributes that cannot be filtered server side.
	 */
	protected function applyLocalFilters(): void {
		$this->entries = [];
		foreach (array_keys($this->ldapEntries) as $index) {
			$this->entries[] = $index;
		}
		// get custom filter functions
		$filterFunctions = [];
		$modules = $this->type->getModules();
		foreach ($modules as $module) {
			$moduleObj = moduleCache::getModule($module, $this->type->getScope());
			foreach (array_keys($this->filters) as $filterAttribute) {
				$attributeName = strtolower($filterAttribute);
				$filterFunction = $moduleObj->getListFilterFunction($attributeName);
				if ($filterFunction !== null) {
					$filterFunctions[$filterAttribute] = $filterFunction;
				}
			}
		}
		$toFilter = [];
		foreach ($this->filters as $filterAttribute => $filterValue) {
			if ($this->isAttributeFilteredByServer($filterAttribute) || ($filterValue === '')) {
				continue;
			}
			foreach ($this->entries as $index) {
				if (in_array($index, $toFilter)) {
					continue;
				}
				$regex = str_replace(['*'], ['.*'], $filterValue);
				$regex = '/' . $regex . '/i';
				if (!empty($filterFunctions[$filterAttribute])) {
					$value = $this->ldapEntries[$index][$filterAttribute] ?? null;
					if (!$filterFunctions[$filterAttribute]($value, $filterValue)) {
						$toFilter[] = $index;
					}
				}
                elseif (!$this->isFilterMatching($this->ldapEntries[$index], $filterAttribute, $regex)) {
					$toFilter[] = $index;
				}
			}
		}
		foreach ($toFilter as $index) {
            $pos = array_search($index, $this->entries);
            if ($pos !== false) {
				unset($this->entries[$pos]);
			}
		}
		$this->entries = array_values($this->entries);
	}

	/**
	 * Checks if the given LDAP data matches the filter.
	 *
	 * @param array<string, string|string[]> $data LDAP attributes
	 * @param string $filterAttribute filter attribute name
	 * @param string $regex filter attribute regex
     * @return bool filter matches the entry
	 */
	protected function isFilterMatching(&$data, $filterAttribute, $regex): bool {
		if ($filterAttribute == self::ATTR_ACCOUNT_STATUS) {
			return preg_match($regex, $data[self::ATTR_ACCOUNT_STATUS][0]);
		}
		if (!isset($data[$filterAttribute])) {
			return false;
		}
		foreach ($data[$filterAttribute] as $value) {
			if (preg_match($regex, $value)) {
				return true;
			}
		}
		return false;
	}

	/**
	 * Forces a refresh of the LDAP data.
	 * Function must be called before $this->refresh option is checked to load new LDAP data (e.g. in listGetParams).
	 */
	protected function forceRefresh(): void {
		$this->refresh = true;
		if (isset($_GET['norefresh'])) {
			unset($_GET['norefresh']);
		}
	}

	/**
	 * Returns a list of additional LDAP attributes that should be read.
	 * This can be used to show additional data even if the user selected other attributes to show in the list.
	 *
	 * @return string[] additional attribute names
	 */
	protected function getAdditionalLDAPAttributesToRead(): array {
		$attrs = [];
		if ($this->showAccountStatus) {
			$modules = $_SESSION['config']->get_AccountModules($this->type->getId());
			foreach ($modules as $module) {
				$moduleObject = moduleCache::getModule($module, $this->type->getScope());
                if (!($moduleObject instanceof AccountStatusProvider)) {
                    continue;
				}
				$attrs = array_merge($attrs, $moduleObject->getAccountStatusRequiredAttributes($this->type));
			}
		}
		return $attrs;
	}

	/**
	 * Returns a list of lamListTool objects to display next to the edit/delete buttons.
	 *
	 * @return lamListTool[] tools
	 */
	protected function getAdditionalTools(): array {
		return [];
	}

	/**
	 * Returns a list of possible configuration options.
	 *
	 * @return lamListOption[] list of lamListOption objects
	 */
	protected function listGetAllConfigOptions(): array {
		$options = [];
		$listSizeOption = new lamSelectListOption(_("Maximum list entries"),
            ['10', '20', '30', '50', '75', '100', '500', '1000'], self::LIST_SIZE_OPTION_NAME);
		$listSizeOption->setHelpID('208');
		$listSizeOption->setValue((string) $this->maxPageEntries);
		$options[] = $listSizeOption;
		if ($this->isSupportingAccountStatus()) {
			$options[] = new lamBooleanListOption(_('Show account status'), self::ACCOUNT_STATUS_OPTION_NAME);
		}
		return $options;
	}

	/**
	 * Prints the list configuration page.
	 */
	protected function listPrintConfigurationPage(): void {
		echo "<div id=\"settingsDialog\" class=\"hidden dialog-content\">\n";
		echo "<form id=\"settingsDialogForm\" action=\"list.php?type=" . $this->type->getId() . "&amp;norefresh=true\" method=\"post\">\n";

		$configContainer = new htmlResponsiveRow();
		for ($i = 0; $i < count($this->configOptions); $i++) {
			$configContainer->add($this->configOptions[$i]->getMetaHTML());
		}
		$configContainer->add(new htmlHiddenInput('saveConfigOptions', 'ok'));
		addSecurityTokenToMetaHTML($configContainer);

		parseHtml('', $configContainer, [], false);

		echo '</form>';
		echo "</div>\n";
	}

	/**
	 * Returns the configuration option with the given ID.
	 *
	 * @param string $ID ID
     * @return ?lamListOption option
	 */
	protected function listGetConfigOptionByID(string $ID): ?lamListOption {
		for ($i = 0; $i < count($this->configOptions); $i++) {
			if ($this->configOptions[$i]->getID() === $ID) {
				return $this->configOptions[$i];
			}
		}
		return null;
	}

	/**
	 * Called when the configuration options changed.
	 */
	protected function listConfigurationChanged(): void {
		$sizeOption = $this->listGetConfigOptionByID(self::LIST_SIZE_OPTION_NAME);
		if ($sizeOption->getValue() != null) {
			$this->maxPageEntries = intval($sizeOption->getValue());
		}
		// if account status was activated, reload LDAP data
		if ($this->isSupportingAccountStatus()) {
			$asOption = $this->listGetConfigOptionByID(self::ACCOUNT_STATUS_OPTION_NAME);
			$asOptionOldValue = $this->showAccountStatus;
			$this->showAccountStatus = ($asOption instanceof lamBooleanListOption) && $asOption->isSelected();
			if ($this->showAccountStatus && !$asOptionOldValue) {
				$this->forceRefresh();
			}
		}
	}

	/**
	 * Prints messages when another page (e.g. delete/upload) redirects to the list view.
	 */
	protected function listPrintRedirectMessages():void {
		if (isset($_GET['deleteAllOk'])) {
			StatusMessage('INFO', _('Deletion was successful.'));
		}
        elseif (isset($_GET['uploadAllOk'])) {
			StatusMessage('INFO', _("Upload has finished"));
			if (isset($_SESSION['mass_pdf']['file'])) {
				$tempFilesManager = new LamTemporaryFilesManager();
				StatusMessage('INFO',
					_('You can download your PDF files %shere%s.'),
					'',
					[
						'<a href="' . $tempFilesManager->getDownloadLink($_SESSION['mass_pdf']['file']) . '">',
						'</a>'
					]);
			}
		}
        elseif (isset($_GET['accountEditInvalidID'])) {
			StatusMessage('WARN', _('Please do not edit multiple accounts in parallel in multiple browser tabs.'));
		}
		if (isset($_SESSION['listRedirectMessages'])) {
			for ($i = 0; $i < count($_SESSION['listRedirectMessages']); $i++) {
				call_user_func_array(StatusMessage(...), $_SESSION['listRedirectMessages'][$i]);
			}
			unset($_SESSION['listRedirectMessages']);
		}
	}

	/**
	 * Injects values for the virtual account status attribute to make it sortable.
	 */
	private function injectAccountStatusAttribute(): void {
		$entryCount = count($this->ldapEntries);
		for ($i = 0; $i < $entryCount; $i++) {
			$accountStatus = AccountStatus::fromAttributes($this->type, $this->ldapEntries[$i]);
			$status = self::FILTER_UNLOCKED;
			if ($accountStatus->isLocked()) {
				$status = self::FILTER_LOCKED;
			}
            elseif ($accountStatus->isPartiallyLocked()) {
				$status = self::FILTER_SEMILOCKED;
			}
            elseif ($accountStatus->isPartiallyExpired() || $accountStatus->isExpired()) {
				$status = self::FILTER_EXPIRED;
			}
			// add virtual attribute
			$this->ldapEntries[$i][self::ATTR_ACCOUNT_STATUS][0] = $status;
		}
	}

	/**
	 * Returns the account status.
	 *
	 * @param array<string, string[]|string> $attrs LDAP attributes
	 * @return htmlElement content
	 */
	private function getAccountStatus($attrs): htmlElement {
		$statusContent = new htmlGroup();
		$accountStatus = AccountStatus::fromAttributes($this->type, $attrs);
		$mainIcon = 'unlocked.svg';
		$altText = _('Unlocked');
		if ($accountStatus->isLocked()) {
			$mainIcon = 'locked.svg';
			$altText = _('Locked');
		}
        elseif ($accountStatus->isPartiallyLocked()) {
			$mainIcon = 'partiallyLocked.svg';
			$altText = _('Partially locked');
		}
        elseif ($accountStatus->isExpired()) {
			$mainIcon = 'expired.svg';
			$altText = _('Expired');
		}
        elseif ($accountStatus->isPartiallyExpired()) {
			$mainIcon = 'expired.svg';
			$altText = _('Expired');
		}
		$statusIcon = new htmlImage('../../graphics/' . $mainIcon, null, null, $altText);
		$statusIcon->setCSSClasses(['icon']);
		if (!empty($accountStatus->getDetails())) {
			$detailsTable = new htmlTable();
			foreach ($accountStatus->getDetails() as $detail) {
				$label = new htmlOutputText($detail->getDetails());
				$label->setNoWrap(true);
				$detailsTable->addElement($label);
				$statusDetailIcon = new htmlImage('../../graphics/' . $detail->getIcon(), '16px', '16px');
				$statusDetailIcon->setCSSClasses(['fixed-size-16']);
				$detailsTable->addElement($statusDetailIcon);
				$detailsTable->addNewLine();
			}
			$statusIcon->setHelpData(_('Account status'), $detailsTable);
		}
		$statusContent->addElement($statusIcon);
		return $statusContent;
	}

}

/**
 * Represents a tool which can be included in the account lists.
 *
 * @package lists
 * @author Roland Gruber
 */
class lamListTool {

	/** tool name */
	private string $name;
	/** tool image */
	private string $image;
	/** link target */
	private string $target;

	/**
	 * Constructor
	 *
	 * @param string $name tool name
	 * @param string $image image file
	 * @param string $target target page
	 */
	public function __construct(string $name, string $image, string $target) {
		$this->name = $name;
		$this->image = $image;
		$this->target = $target;
	}

	/**
	 * Returns the name of the tool image.
	 * The image is returned without path (e.g. mytool.png). All images must reside in the graphics folder.
	 *
	 * @return string image name
	 */
	public function getImage(): string {
		return $this->image;
	}

	/**
	 * Returns the tool name.
	 * This is used for the tool tip.
	 *
	 * @return string name
	 */
	public function getName(): string {
		return $this->name;
	}

	/**
	 * Returns the PHP file (relative to 'templates/lists') which will be the target for this tool.
	 * The target page will be opened with two GET parameters: DN and type (e.g. user)
	 *
	 * @return string page file (e.g. 'mytool.php')
	 */
	public function getLinkTarget(): string {
		return $this->target;
	}

}

/**
 * Represents a list configuration option.
 *
 * @package lists
 * @author Roland Gruber
 */
abstract class lamListOption {

	/** unique ID */
	private string $ID;
	/** option value */
	private ?string $value = null;

	/**
	 * Creates a new config option.
	 *
	 * @param string $ID unique ID
	 */
	public function __construct(string $ID) {
		$this->ID = $ID;
	}

	/**
	 * Returns the option ID.
	 *
	 * @return string ID
	 */
	public function getID(): string {
		return $this->ID;
	}

	/**
	 * Fills the config option from POST data.
	 */
	abstract public function fillFromPostData(): void;

	/**
	 * Returns the option value. The value must not contain "=" and ";".
	 *
	 * @return string|null value
	 */
	public function getValue(): ?string {
		return $this->value;
	}

	/**
	 * Sets the config option value. The value must not contain "=" and ";".
	 *
	 * @param string $value value
	 */
	public function setValue(string $value): void {
		if ((strpos($value, '=') > -1) || (strpos($value, ';') > -1)) {
			logNewMessage(LOG_ERR, "Invalid value for list option: " . $value);
            die();
		}
		$this->value = $value;
	}

	/**
	 * Returns the meta HTML data to display this option.
	 *
	 * @return htmlResponsiveRow meta HTML
	 */
	abstract public function getMetaHTML(): htmlResponsiveRow;

}

/**
 * Boolean option for list configuration.
 *
 * @package lists
 * @author Roland Gruber
 */
class lamBooleanListOption extends lamListOption {

	/** option name */
	private string $name;

	/**
	 * Creates a new boolean option.
	 *
	 * @param string $name name to show on config page
	 * @param string $ID unique ID
	 */
	public function __construct(string $name, string $ID) {
		parent::__construct($ID);
		$this->name = $name;
	}

	/**
	 * Returns if this option is selected.
	 *
	 * @return bool true, if selected
	 */
	public function isSelected(): bool {
		return ($this->getValue() === "1");
	}

	/**
	 * {@inheritDoc}
	 */
	public function fillFromPostData(): void {
		if (isset($_POST[$this->getID()])) {
			$this->setValue("1");
		}
		else {
			$this->setValue("0");
		}
	}

	/**
	 * {@inheritDoc}
	 * @see lamListOption::getMetaHTML()
	 */
	public function getMetaHTML(): htmlResponsiveRow {
		$return = new htmlResponsiveRow();
		$return->add(new htmlResponsiveInputCheckbox($this->getID(), $this->isSelected(), $this->name));
		return $return;
	}

}

/**
 * Boolean option for list configuration.
 *
 * @package lists
 * @author Roland Gruber
 */
class lamSelectListOption extends lamListOption {

	/** option name */
	private string $name;
	/** @var string[] possible select options */
	private array $options;
	/** help ID */
	private ?string $helpID = null;

	/**
	 * Creates a new selection list option.
	 *
	 * @param string $name name to show on config page
	 * @param string[] $options list of possible values
	 * @param string $ID unique ID
	 */
	public function __construct(string $name, array $options, string $ID) {
		parent::__construct($ID);
		$this->name = $name;
		$this->options = $options;
	}

	/**
	 * Sets the help ID.
	 *
	 * @param string $id help ID
	 */
	public function setHelpID($id): void {
		$this->helpID = $id;
	}

	/**
	 * {@inheritDoc}
	 */
	public function fillFromPostData(): void {
		if (isset($_POST[$this->getID()])) {
			$this->setValue($_POST[$this->getID()]);
		}
		else {
			$this->setValue('');
		}
	}

	/**
	 * {@inheritDoc}
	 * @see lamListOption::getMetaHTML()
	 */
	public function getMetaHTML(): htmlResponsiveRow {
		$return = new htmlResponsiveRow();
		$return->add(new htmlResponsiveSelect($this->getID(), $this->options, [$this->getValue()], $this->name, $this->helpID));
		return $return;
	}

}
