<?php
namespace LAM\UPLOAD;
/*

  This code is part of LDAP Account Manager (http://www.ldap-account-manager.org/)
  Copyright (C) 2004 - 2026  Roland Gruber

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

use htmlButton;
use htmlDiv;
use htmlForm;
use htmlJavaScript;
use htmlLink;
use htmlResponsiveRow;
use LAM\TYPES\TypeManager;

/**
* Creates LDAP accounts for file upload.
*
* @author Roland Gruber
* @package tools
*/

/** security functions */
include_once __DIR__ . "/../../lib/security.inc";
/** access to configuration */
include_once __DIR__ . '/../../lib/config.inc';
/** LDAP handle */
include_once __DIR__ . '/../../lib/ldap.inc';
/** status messages */
include_once __DIR__ . '/../../lib/status.inc';
/** account modules */
include_once __DIR__ . '/../../lib/modules.inc';
/** PDF */
include_once __DIR__ . '/../../lib/pdf.inc';
/** file upload */
include_once __DIR__ . '/../../lib/upload.inc';


// Start session
startSecureSession();
enforceUserIsLoggedIn();

// check if this tool may be run
checkIfToolIsActive('toolFileUpload');

// die if no write access
if (!checkIfWriteAccessIsAllowed()) {
    die();
}

// Redirect to startpage if user is not logged in
if (!isLoggedIn()) {
	metaRefresh("../login.php");
	exit;
}

// Set correct language, codepages, ....
setlanguage();

$generateUserNames = ($_SESSION['mass_generateUserNames'] ?? false) === true;
Uploader::checkUploadId($_GET['uploadId'] ?? null);
$typeId = htmlspecialchars($_SESSION['mass_typeId']);
$typeManager = new TypeManager();
$type = $typeManager->getConfiguredType($typeId);
if ($type === null) {
	logNewMessage(LOG_ERR, 'User tried to access invalid upload type: ' . $typeId);
	die();
}

// check if account type is ok
if ($type->isHidden()) {
	logNewMessage(LOG_ERR, 'User tried to access hidden upload: ' . $type->getId());
	die();
}
if (!checkIfNewEntriesAreAllowed($type->getId()) || !checkIfWriteAccessIsAllowed($type->getId())) {
	logNewMessage(LOG_ERR, 'User tried to access forbidden upload: ' . $type->getId());
	die();
}

if (isset($_POST['downloadCsv'])) {
	validateSecurityToken();
	if (!$generateUserNames || (($_SESSION['mass_resultsReady'] ?? null) !== $_GET['uploadId'])) {
		http_response_code(403);
		exit;
	}
	header('Content-Type: text/csv; charset=UTF-8');
	header('Content-Disposition: attachment; filename="lam-upload.csv"');
	header('Cache-Control: no-store');
	$uploader = new Uploader($type);
	$uploader->writeResults(fopen('php://output', 'wb'));
	exit;
}

include_once __DIR__ . '/../../lib/adminHeader.inc';
$container = new htmlResponsiveRow();
$url = '../misc/ajax.php?function=upload&typeId=' . $type->getId();
if ($generateUserNames) {
	$url .= '&uploadId=' . $_SESSION['mass_uploadId'];
}
$javaScript = new htmlJavaScript('window.lam.upload.continueUpload(\'' . $url . '\', \'' . getSecurityTokenName() . '\', \'' . getSecurityTokenValue() . '\');');
$contentDiv = new htmlDiv('uploadContent', $javaScript, ['smallPaddingContent']);
$container->add($contentDiv);
if ($generateUserNames) {
	$row = new htmlResponsiveRow();
	$row->add(new htmlButton('downloadCsv', _('Download results as CSV')));
	$link = new htmlLink(_('Back to list'), '../lists/list.php?type=' . $typeId);
	$link->setId('uploadBackToList');
	$row->add($link);
	addSecurityTokenToMetaHTML($row);
	$form = new htmlForm('uploadResultsForm', 'massDoUpload.php?uploadId=' . $_SESSION['mass_uploadId'], $row);
	$container->add(new htmlDiv('uploadResults', $form, ['smallPaddingContent', 'hidden']));
}
parseHtml(null, $container, [], false);

include_once __DIR__ . '/../../lib/adminFooter.inc';
